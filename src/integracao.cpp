#include "integracao.hpp"
#include "hop.hpp"
#include "mongo.hpp" // Classe mongo, pra chamar o MongoDB
#include "postgres.hpp" // Classes postgres e Transação, para falar com o PostgresSQL
#include "ufs.hpp"

#include <iostream>
#include <stdexcept>

namespace uni { // Definimos todo esse namespace como uni

using namespace std;

// Lock para evitar dois carregamentos de uma vez só

// (duas pessoas rodando ETL ao mesmo tempo)
static void obterTravaDeCarga(Postgres& trava) {
    if (trava.linhas("SELECT to_json(pg_try_advisory_lock(207138626))").front() != true)
        throw runtime_error("Já existe uma carga em execução neste banco analítico");
}


Json iniciarDw(const Config& cfg) {
    // Conecta no DW como admin, pra conseguir criar as tabelas, as views
    Postgres pg(cfg.exigir("DW_ADMIN_DSN")); // Lê a variável do env
    Transacao tx(pg); // Transação, tudo abaixo só roda se conseguirmos chegar no confirmar lá no final

    // Para cada arquivo, executa cada um
    for (const auto* arquivo : {"02_dw.sql", "03_transformacoes.sql"})
        pg.executar(lerArquivo(cfg.raiz / "sql" / arquivo));

    // Cria o usuário de integração só se ele não existir 
    if (pg.linhas("SELECT to_json(EXISTS (SELECT 1 FROM pg_roles WHERE rolname = 'universidade_etl'))").front() != true)
        pg.executar("CREATE ROLE universidade_etl LOGIN");
    pg.executar("ALTER ROLE universidade_etl PASSWORD " + pg.literal(cfg.exigir("DW_ETL_PASSWORD")));

    // Descobre o nome do banco atual, dá ao universidade_etl permissão pra conectar nele
    const auto banco = pg.linhas("SELECT to_json(current_database())").front().get<Texto>();
    pg.executar("GRANT CONNECT ON DATABASE " + pg.identificador(banco) + " TO universidade_etl");
    pg.executar(lerArquivo(cfg.raiz / "sql" / "04_permissoes.sql"));

    // Confirma a transação, e retorna dizendo que foi configurado
    tx.confirmar();
    return "Esquemas stg e dw e usuário universidade_etl configurados.";
}

static Json extrairFontes(const Config& cfg, const Modelo& modelo) {

    // Três conexões, uma de escrita e duas de leitura 
    Postgres dw(cfg.exigir("DW_DSN"));
    Postgres pg(cfg.exigir("PG_DSN"));
    Mongo mongo(cfg, modelo);
    Transacao gravacao(dw); // Tudo que for gravado no dw, entra junto ou não entra nada 
    Transacao leituraPg(pg, "BEGIN ISOLATION LEVEL REPEATABLE READ READ ONLY"); // Faz uma cópia, se rolar uma operação de crud, não altera nada

    // Os CSVs da UFS mudaram desde a última carga? Compara a assinatura dos arquivos locais
    // com a guardada em stg.ufs_versao. Se forem iguais, mantém stg.ufs e não reenvia os CSVs
    // (evita mandar ~56 MB pela internet a cada carga). PostgreSQL e MongoDB são sempre copiados.
    const auto assinaturaUfs = assinaturaArquivosUfs(cfg);
    const bool manterUfs = dw.linhas(
        "SELECT to_json(EXISTS (SELECT 1 FROM stg.ufs_versao WHERE assinatura = " + dw.literal(assinaturaUfs) +
        ") AND EXISTS (SELECT 1 FROM stg.ufs))").front() == true;

    // Esvazia a bancada inteira, inclusive as c_ para começar do zero
    dw.executar("TRUNCATE stg.universidade, stg.contagem, stg.c_departamento, stg.c_disciplina, "
                "stg.c_professor, stg.c_semestre, stg.c_fato");
    if (!manterUfs) dw.executar("TRUNCATE stg.ufs, stg.ufs_versao");

    // Faz as contagens de cada banco, isso depois vai para a tabela do SQL lá
    vector<Lista> contagens;
    auto totais = Json{{"UFS", 0}, {"PostgreSQL", 0}, {"MongoDB", 0}};
    const auto registrar = [&](const Texto& origem, const Texto& nome, size_t n) {
        contagens.push_back({origem, nome, to_string(n)});
        totais[origem] = totais.at(origem).get<size_t>() + n;
    };

    if (manterUfs) {
        // CSVs inalterados: só registra quantas linhas de cada arquivo já estão em stg.ufs
        const auto existentes = dw.linhas("SELECT json_object_agg(arquivo, n) FROM "
                                          "(SELECT arquivo, count(*) AS n FROM stg.ufs GROUP BY arquivo) q").front();
        for (const auto& arquivo : listarArquivosUfs())
            registrar("UFS", arquivo.nome, existentes.value(arquivo.nome, size_t{0}));
    } else {
        // Criar a tabela, inicialmente dos csvs, inserindo em massa por lá
        dw.copiar("COPY stg.ufs (arquivo, linha, dados) FROM STDIN", [&](const auto& enviar) {
            // Para cada um dos arquivos csv, pega o conteúdo deles
            for (const auto& arquivo : listarArquivosUfs()) {
                const auto n = lerLinhasUfs(cfg, arquivo, [&](size_t linha, const Json& dados) {
                    // Manda as três colunas: arquivo, número da linha e json
                    enviar({arquivo.nome, to_string(linha), dados.dump()});
                });
                registrar("UFS", arquivo.nome, n); // Registra quantas linhas vieram
            }
        });
        // Guarda a assinatura dos CSVs enviados, para a próxima carga saber se precisa reenviar
        dw.executar("INSERT INTO stg.ufs_versao (assinatura) VALUES (" + dw.literal(assinaturaUfs) + ")");
    }
    totais["CSVs UFS"] = manterUfs ? "inalterados: mantidos no stg.ufs" : "enviados para stg.ufs";

    // Fazendo o dump no esquema da universidade
    const auto colecoes = mongo.listarColecoes(); // Listamos todos para ver se tem alguma coleção faltante
    for (const auto& [nome, _] : modelo.tabelas)
        if (!colecoes.contains(nome)) throw runtime_error("Coleção MongoDB ausente: " + nome);
    mongo.lerInstantaneo([&] { // Mesmo principio de antes, pegamos uma foto, e então os dados para o esquema da universidade
        dw.copiar("COPY stg.universidade (origem, tabela, chave, dados) FROM STDIN", [&](const auto& enviar) {
            const auto importar = [&](const Texto& origem, const Texto& nome, Json linhas, const Lista& pk) {
                registrar(origem, nome, linhas.size());
                for (auto& linha : linhas) {
                    const auto chave = selecionar(linha, pk); // Chave primária
                    for (const char* campo : {"_id", "senha", "email", "telefone", "login", "data_nascimento", "salario"})
                        linha.erase(campo); // Apaga os dados pessoais
                    enviar({origem, nome, chave.dump(), linha.dump()}); // Envia o dumb sem os dados pessoas
                }
            };


            // Copia cada tabela duas vezes, uma pro postgres e uma pro mongodb, pra gente ter origem e a tabela respectiva
            for (const auto& [nome, tabela] : modelo.tabelas) {
                importar("PostgreSQL", nome,
                         pg.linhas("SELECT row_to_json(t) FROM universidade." + pg.identificador(nome) + " t"), tabela.pk);
                importar("MongoDB", nome, mongo.buscar(nome), tabela.pk);
            }
        });
    });

    // Contagens e confirmação da transação
    dw.copiar("COPY stg.contagem (origem, conjunto, linhas) FROM STDIN", [&](const auto& enviar) {
        for (const auto& contagem : contagens) enviar(contagem);
    });
    leituraPg.confirmar();
    gravacao.confirmar();
    return totais;
}

Json prepararFontes(const Config& cfg, const Modelo& modelo) {
    Postgres trava(cfg.exigir("DW_DSN"));
    obterTravaDeCarga(trava);
    return extrairFontes(cfg, modelo);
}

// Função para executar ETL
Json executarEtl(const Config& cfg, const Modelo& modelo) {
    Postgres trava(cfg.exigir("DW_DSN"));
    obterTravaDeCarga(trava); // Obter a trava para não executarmos dois etls simultaneamente
    const auto fontes = extrairFontes(cfg, modelo);
    cout << "Linhas extraídas por fonte " << fontes.dump() << endl;

    // No HOP que temos nosso ETL
    const int codigo = iniciarHop(cfg, "hop-run", {"-j", "Universidade", "-r", "local", "-l", "Basic",
                                                "-f", paraUtf8(cfg.raiz / "hop" / "integracao.hwf")});
    if (codigo) throw runtime_error("Workflow Hop retornou código " + to_string(codigo));
    return conferirDw(cfg);
}

// Função pra conferir a DW
Json conferirDw(const Config& cfg) {
    Postgres pg(cfg.exigir("DW_DSN"));
    auto contagens = Json::object();
    // Conta linhas há em cada tabela do esquema estrela
    for (const char* tabela : {"dim_departamento", "dim_disciplina", "dim_professor", "dim_semestre", "fato_turma"})
        contagens[tabela] = pg.linhas("SELECT to_json(count(*)) FROM dw." + pg.identificador(tabela)).front();
    const auto turmas = pg.linhas(R"sql(
        SELECT row_to_json(q) FROM (
            SELECT f.origem, s.ano, count(*) AS turmas, sum(f.matriculados) AS matriculados,
                   count(f.media_notas) AS turmas_com_notas
            FROM dw.v_turma f JOIN dw.dim_semestre s USING (semestre_id)
            GROUP BY f.origem, s.ano ORDER BY f.origem, s.ano
        ) q
    )sql");
    return {{"linhas", contagens}, {"turmas_por_fonte_e_ano", turmas}};
}

// Retorno como JSON, função pra abrir a GUI do HOP
Json exibirInterfaceHop(const Config& cfg) {
    if (const auto codigo = iniciarHop(cfg, "hop-gui", {}); codigo)
        throw runtime_error("Hop GUI retornou código " + to_string(codigo));
    return "Sessão do Hop GUI iniciada.";
}

} // namespace uni
