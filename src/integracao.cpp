#include "integracao.hpp"
#include "hop.hpp"
#include "mongo.hpp"
#include "postgres.hpp"
#include "ufs.hpp"

#include <iostream>
#include <stdexcept>

namespace uni {

using namespace std;

static void obterTravaDeCarga(Postgres& trava) {
    if (trava.linhas("SELECT to_json(pg_try_advisory_lock(207138626))").front() != true)
        throw runtime_error("Já existe uma carga em execução neste banco analítico");
}

Json iniciarDw(const Config& cfg) {
    Postgres pg(cfg.exigir("DW_ADMIN_DSN"));
    Transacao tx(pg);
    for (const auto* arquivo : {"02_dw.sql", "03_transformacoes.sql"})
        pg.executar(lerArquivo(cfg.raiz / "sql" / arquivo));
    if (pg.linhas("SELECT to_json(EXISTS (SELECT 1 FROM pg_roles WHERE rolname = 'universidade_etl'))").front() != true)
        pg.executar("CREATE ROLE universidade_etl LOGIN");
    pg.executar("ALTER ROLE universidade_etl PASSWORD " + pg.literal(cfg.exigir("DW_ETL_PASSWORD")));
    const auto banco = pg.linhas("SELECT to_json(current_database())").front().get<Texto>();
    pg.executar("GRANT CONNECT ON DATABASE " + pg.identificador(banco) + " TO universidade_etl");
    pg.executar(lerArquivo(cfg.raiz / "sql" / "04_permissoes.sql"));
    tx.confirmar();
    return "Esquemas stg e dw e usuário universidade_etl configurados.";
}

static Json extrairFontes(const Config& cfg, const Modelo& modelo) {
    Postgres dw(cfg.exigir("DW_DSN"));
    Postgres pg(cfg.exigir("PG_DSN"));
    Mongo mongo(cfg, modelo);
    Transacao gravacao(dw);
    Transacao leituraPg(pg, "BEGIN ISOLATION LEVEL REPEATABLE READ READ ONLY");
    dw.executar("TRUNCATE stg.universidade, stg.ufs, stg.contagem, stg.c_departamento, stg.c_disciplina, "
                "stg.c_professor, stg.c_semestre, stg.c_fato");
    vector<Lista> contagens;
    auto totais = Json{{"UFS", 0}, {"PostgreSQL", 0}, {"MongoDB", 0}};
    const auto registrar = [&](const Texto& origem, const Texto& nome, size_t n) {
        contagens.push_back({origem, nome, to_string(n)});
        totais[origem] = totais.at(origem).get<size_t>() + n;
    };
    dw.copiar("COPY stg.ufs (arquivo, linha, dados) FROM STDIN", [&](const auto& enviar) {
        for (const auto& arquivo : listarArquivosUfs()) {
            const auto n = lerLinhasUfs(cfg, arquivo, [&](size_t linha, const Json& dados) {
                enviar({arquivo.nome, to_string(linha), dados.dump()});
            });
            registrar("UFS", arquivo.nome, n);
        }
    });
    const auto colecoes = mongo.listarColecoes();
    for (const auto& [nome, _] : modelo.tabelas)
        if (!colecoes.contains(nome)) throw runtime_error("Coleção MongoDB ausente: " + nome);
    mongo.lerInstantaneo([&] {
        dw.copiar("COPY stg.universidade (origem, tabela, chave, dados) FROM STDIN", [&](const auto& enviar) {
            const auto importar = [&](const Texto& origem, const Texto& nome, Json linhas, const Lista& pk) {
                registrar(origem, nome, linhas.size());
                for (auto& linha : linhas) {
                    const auto chave = selecionar(linha, pk);
                    for (const char* campo : {"_id", "senha", "email", "telefone", "login", "data_nascimento", "salario"})
                        linha.erase(campo);
                    enviar({origem, nome, chave.dump(), linha.dump()});
                }
            };
            for (const auto& [nome, tabela] : modelo.tabelas) {
                importar("PostgreSQL", nome,
                         pg.linhas("SELECT row_to_json(t) FROM universidade." + pg.identificador(nome) + " t"), tabela.pk);
                importar("MongoDB", nome, mongo.buscar(nome), tabela.pk);
            }
        });
    });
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

Json executarEtl(const Config& cfg, const Modelo& modelo) {
    Postgres trava(cfg.exigir("DW_DSN"));
    obterTravaDeCarga(trava);
    const auto fontes = extrairFontes(cfg, modelo);
    cout << "Linhas extraídas por fonte " << fontes.dump() << endl;
    const int codigo = iniciarHop(cfg, "hop-run", {"-j", "Universidade", "-r", "local", "-l", "Basic",
                                                "-f", paraUtf8(cfg.raiz / "hop" / "integracao.hwf")});
    if (codigo) throw runtime_error("Workflow Hop retornou código " + to_string(codigo));
    return conferirDw(cfg);
}

Json conferirDw(const Config& cfg) {
    Postgres pg(cfg.exigir("DW_DSN"));
    auto contagens = Json::object();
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

Json exibirInterfaceHop(const Config& cfg) {
    if (const auto codigo = iniciarHop(cfg, "hop-gui", {}); codigo)
        throw runtime_error("Hop GUI retornou código " + to_string(codigo));
    return "Sessão do Hop GUI iniciada.";
}

} // namespace uni
