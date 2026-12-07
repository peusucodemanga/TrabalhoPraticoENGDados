#include "comum.hpp"
#include "demonstracao.hpp"
#include "integracao.hpp"
#include "mongo.hpp"
#include "postgres.hpp"
#include "ufs.hpp"

#include <algorithm>
#include <charconv>
#include <curl/curl.h>
#include <iostream>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#endif

namespace uni {

using namespace std;

// inicializa e encerra o libcurl e o driver C do MongoDB automaticamente via RAII
class Bibliotecas {
public:
    Bibliotecas() {
        if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK)
            throw runtime_error("Não foi possível iniciar a biblioteca de download");
        mongoc_init();
    }
    ~Bibliotecas() {
        mongoc_cleanup();
        curl_global_cleanup();
    }
};

// Função de ajuda ao tentar digitar algo errado
static void mostrarAjuda() {
    cout <<
        "Universidade | CRUD e integração acadêmica\n"
        "Uso: universidade <comando>\n\n"
        "  iniciar-pg       Instala o dump no PostgreSQL\n"
        "  iniciar-mongo    Mapeia e importa os dados no MongoDB\n"
        "  iniciar-dw       Instala a área de preparação e o esquema estrela\n"
        "  demonstrar       Demonstra os quatro métodos CRUD em cada tabela solicitada\n"
        "  baixar-ufs       Atualiza os dez CSVs oficiais\n"
        "  preparar-fontes  Extrai os dados do PostgreSQL, MongoDB e CSVs\n"
        "  etl              Extrai as fontes, executa o Hop e confere a carga\n"
        "  conferir-dw      Consulta dimensões, fatos e totais por ano\n"
        "  interface-hop    Abre o Apache Hop no projeto Universidade\n"
        "  crud             Executa uma operação em um banco\n\n"
        "  universidade crud <pg|mongo> <tabela> <inserir|ler|listar|atualizar|excluir>\n"
        "                [--chave JSON|@arquivo] [--dados JSON|@arquivo] [--limite N]\n";
}

// Função para ler quando mandamos diretórios
static Json lerObjeto(const Texto& entrada, const fs::path& raiz) {
    // Se começar com @, então estamos tratando de um objeto, então lemos a partir da raiz dele
    auto objeto = Json::parse(entrada.starts_with('@') ? lerArquivo(raiz / caminho(entrada.substr(1))) : entrada);
    if (!objeto.is_object()) throw runtime_error("Informe um objeto JSON");
    return objeto;
}

// Função para ler as operações que iremos realizar no banco
static Operacao lerOperacao(const Lista& args, const fs::path& raiz) {
    // Map para mapear as tabelas crud de cada tipo de banco, servindo como operadores
    static const map<Texto, Lista> tabelasCrud{
        {"pg", {"usuario", "professor", "leciona", "turma"}},
        {"mongo", {"usuario", "estudante", "vinculo", "curso"}}
    };

    // Lista de ações que podemos realizar no nosso banco
    static const Lista acoes{"inserir", "ler", "listar", "atualizar", "excluir"};
    if (args.size() < 4) throw runtime_error("Informe banco, tabela e operação no CRUD");
    const auto banco = tabelasCrud.find(args[1]);
    if (banco == tabelasCrud.end()) throw runtime_error("Escolha pg ou mongo");
    if (find(banco->second.begin(), banco->second.end(), args[2]) == banco->second.end())
        throw runtime_error("Tabelas deste CRUD: " + juntar(banco->second, ", "));
    if (find(acoes.begin(), acoes.end(), args[3]) == acoes.end()) throw runtime_error("Operação desconhecida");
    Operacao op{args[2], args[3]};
    for (size_t i = 4; i < args.size(); i += 2) {
        if (i + 1 == args.size()) throw runtime_error("Informe o valor de " + args[i]);
        const auto& valor = args[i + 1];
        if (args[i] == "--chave") op.chave = lerObjeto(valor, raiz);
        else if (args[i] == "--dados") op.dados = lerObjeto(valor, raiz);
        else if (args[i] == "--limite") {
            const auto convertido = from_chars(valor.data(), valor.data() + valor.size(), op.limite);
            if (convertido.ec != errc{} || convertido.ptr != valor.data() + valor.size() ||
                op.limite < 1 || op.limite > 1000)
                throw runtime_error("--limite precisa estar entre 1 e 1000");
        } else {
            throw runtime_error("Opção desconhecida: " + args[i]);
        }
    }
    if (op.acao != "inserir" && op.acao != "listar" && op.chave.empty())
        throw runtime_error("Informe --chave");
    if ((op.acao == "inserir" || op.acao == "atualizar") && op.dados.empty())
        throw runtime_error("Informe --dados");
    return op;
}

static Json executarAplicacao(const Lista& args, const Config& cfg, const Modelo& modelo) {
    const auto& comando = args.front();
    if (comando == "crud") {
        const auto op = lerOperacao(args, cfg.raiz);
        if (args[1] == "pg") return Postgres(cfg.exigir("PG_DSN")).executarCrud(modelo, op);
        // executa a operação CRUD no MongoDB
        return Mongo(cfg, modelo).executarCrud(op);
    }
    if (args.size() != 1) throw runtime_error("Este comando não aceita argumentos extras");
    if (comando == "iniciar-pg") return iniciarPostgres(cfg);
    // mapeia as coleções e importa os dados do PostgreSQL para o MongoDB
    if (comando == "iniciar-mongo") return iniciarMongo(cfg, modelo);
    if (comando == "iniciar-dw") return iniciarDw(cfg); // Instalar nosso dataware house
    if (comando == "demonstrar") return demonstrarCrud(cfg, modelo); 
    if (comando == "baixar-ufs") return baixarArquivosUfs(cfg); // Baixar os dados csv do site da ufs
    if (comando == "preparar-fontes") return prepararFontes(cfg, modelo);
    if (comando == "etl") return executarEtl(cfg, modelo); // Comando para executar o ETL
    if (comando == "conferir-dw") return conferirDw(cfg); // Conferir as contagens
    if (comando == "interface-hop") return exibirInterfaceHop(cfg); // Abrir o Apache Hop para vermos a pipeline
    throw runtime_error("Comando desconhecido: " + comando);
}

static int iniciarPrograma(const Lista& argumentos) {
    try {
        if (argumentos.empty() || argumentos.front() == "-h" || argumentos.front() == "--ajuda" ||
            argumentos.front() == "--help") {
            mostrarAjuda();
            return 0;
        }
        const Bibliotecas libs;
        const Config config(fs::current_path());
        const Modelo modelo(config.raiz);
        const auto resultado = executarAplicacao(argumentos, config, modelo);
        cout << resultado.dump(2) << '\n';
        return resultado.is_null() ? 1 : 0;
    } catch (const Json::parse_error&) {
        cerr << "Erro: JSON inválido. Confira a sintaxe ou passe @arquivo.json.\n";
    } catch (const exception& erro) {
        cerr << "Erro: " << erro.what() << '\n';
    }
    return 2;
}

} // namespace uni

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    uni::Lista argumentos;
    for (int i = 1; i < argc; ++i) argumentos.push_back(uni::paraUtf8(uni::fs::path(argv[i])));
    return uni::iniciarPrograma(argumentos);
}
#else
int main(int argc, char** argv) {
    return uni::iniciarPrograma(uni::Lista(argv + 1, argv + argc));
}
#endif
