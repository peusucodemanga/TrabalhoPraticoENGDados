#include "hop.hpp"
#include "postgres.hpp"

#include <regex>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace uni {

using namespace std;

// Arquivo que abre o Apache Hop (hop-run pro ETL, hop-gui pra interface) já configurado pro nosso DW

// Transforma o caminho do certificado num formato que a URL do JDBC aceita
// (troca \ por / e codifica caracteres especiais, tipo espaço vira %20)
static Texto codificarCaminhoJdbc(const Texto& valor) {
    const Texto alfabeto = "0123456789ABCDEF";
    Texto saida;
    for (const unsigned char ch : valor) {
        if (ch == '\\') saida += '/';
        else if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                 (ch >= '0' && ch <= '9') || Texto("/:-._~").find(ch) != Texto::npos)
            saida += static_cast<char>(ch);
        else {
            saida += '%';
            saida += alfabeto[ch >> 4];
            saida += alfabeto[ch & 15];
        }
    }
    return saida;
}

// Prepara tudo que o Hop precisa e devolve as variáveis de ambiente que vamos passar pra ele
static map<Texto, Texto> configurarHop(const Config& cfg) {
    // Quebra o DW_DSN (do .env) em partes: host, porta, banco, usuário, senha...
    const auto pg = obterParametrosPostgres(cfg.exigir("DW_DSN"));
    const auto opcao = [&](const Texto& chave, const Texto& padrao = "") {
        const auto p = pg.find(chave);
        return p == pg.end() ? padrao : p->second; // Se não tiver no DSN, usa o padrão
    };
    const auto host = opcao("host", "localhost");
    const auto nome = opcao("dbname", "universidade_dw");
    const auto porta = opcao("port", "5432");
    // Valida pra não deixar passar nada estranho na conexão do Hop
    if (!regex_match(host, regex("[a-zA-Z0-9_.-]+")) ||
        !regex_match(nome, regex("[a-zA-Z0-9_]+")) ||
        !regex_match(porta, regex("[0-9]+")))
        throw runtime_error("Informe DNS ou IPv4, porta e nome de database válidos em DW_DSN");
    // A pasta hop/ do repositório é o projeto "Universidade" do Hop
    // A configuração do Hop fica em hop/.runtime (fora do git), pra não mexer na instalação do Hop
    const auto projeto = cfg.raiz / "hop";
    const auto runtime = projeto / ".runtime";
    fs::create_directories(runtime / "audit");
    const auto destino = runtime / "hop-config.json";
    auto registro = Json{{"projectName", "Universidade"}, {"projectHome", paraUtf8(projeto)},
                        {"configFilename", "project-config.json"}};
    // Lê o hop-config.json se já existir e só ajusta a parte de projetos (mantém o resto, tipo idioma)
    auto ajustes = fs::exists(destino) ? Json::parse(lerArquivo(destino)) : Json::object();
    auto& preferencias = ajustes["projectsConfig"];
    preferencias["enabled"] = true;
    preferencias["projectMandatory"] = true;
    preferencias["defaultProject"] = "Universidade";
    auto& configuracoes = preferencias["projectConfigurations"];
    configuracoes = Json::array({registro});
    gravarArquivo(destino, ajustes.dump(2) + "\n");
    // Variáveis de ambiente do Hop
    // As HOP_DW_* são as que a conexão "Universidade DW" (hop/metadata) usa: ${HOP_DW_HOST}, ${HOP_DW_PORT}...
    // As do final vão vazias de propósito, pro Hop não receber as senhas das outras bases
    return {
        {"HOP_IMPORT_ENVIRONMENT_VARIABLES", "Y"},
        {"HOP_DW_HOST", host}, {"HOP_DW_PORT", porta}, {"HOP_DW_DATABASE", nome},
        {"HOP_DW_USER", opcao("user", "universidade_etl")}, {"HOP_DW_PASSWORD", opcao("password")},
        {"HOP_DW_SSLMODE", opcao("sslmode", "prefer")}, {"HOP_DW_ROOTCERT", codificarCaminhoJdbc(opcao("sslrootcert"))},
        {"HOP_CONFIG_FOLDER", paraUtf8(runtime)}, {"HOP_AUDIT_FOLDER", paraUtf8(runtime / "audit")},
        {"HOP_JAVA_HOME", cfg.obter("HOP_JAVA_HOME")},
        {"PG_DSN", ""}, {"MONGO_URI", ""}, {"DW_ADMIN_DSN", ""}, {"DW_DSN", ""}, {"DW_ETL_PASSWORD", ""},
    };
}

#ifdef _WIN32
// Só no Windows: coloca as variáveis de ambiente enquanto o objeto existe, e quando ele some
// (no destrutor) volta tudo como estava antes
class AmbienteTemporario {
    map<Texto, Texto> anteriores;

public:
    explicit AmbienteTemporario(const map<Texto, Texto>& variaveis) {
        for (const auto& [chave, valor] : variaveis) {
            anteriores[chave] = ambiente(chave);
            const auto nome = caminho(chave).wstring();
            const auto dados = caminho(valor).wstring();
            SetEnvironmentVariableW(nome.c_str(), valor.empty() ? nullptr : dados.c_str());
        }
    }
    ~AmbienteTemporario() {
        for (const auto& [chave, valor] : anteriores) {
            const auto nome = caminho(chave).wstring();
            const auto dados = caminho(valor).wstring();
            SetEnvironmentVariableW(nome.c_str(), valor.empty() ? nullptr : dados.c_str());
        }
    }
};
#endif

// Abre um programa do Hop (hop-run ou hop-gui), espera ele terminar e devolve o código de saída
// (0 = deu certo, chamado lá no integracao.cpp)
int iniciarHop(const Config& cfg, const Texto& programa, const Lista& argumentos) {
    const auto pasta = fs::absolute(caminho(cfg.exigir("HOP_HOME"))); // Pasta onde o Hop está instalado (.env)
    // No Windows o Hop é .bat, no Linux é .sh
#ifdef _WIN32
    const auto executavel = pasta / caminho(programa + ".bat");
#else
    const auto executavel = pasta / caminho(programa + ".sh");
#endif
    if (!fs::is_regular_file(executavel))
        throw runtime_error("Executável do Hop ausente em " + paraUtf8(pasta));
    auto variaveis = configurarHop(cfg);
#ifdef _WIN32
    // Windows: roda o .bat pelo cmd.exe, passando o executável e os argumentos por variáveis de ambiente
    // (assim não tem problema com espaço ou caractere especial no caminho)
    const auto cmd = caminho(ambiente("SystemRoot")) / "System32" / "cmd.exe";
    variaveis["UNIV_HOP_EXECUTAVEL"] = paraUtf8(executavel);
    wstring linha = L"cmd.exe /d /v:off /s /c \"\"%UNIV_HOP_EXECUTAVEL%\"";
    for (size_t i = 0; i < argumentos.size(); ++i) {
        const Texto nome = "UNIV_HOP_ARG_" + to_string(i);
        variaveis[nome] = argumentos[i];
        linha += L" \"%" + caminho(nome).wstring() + L"%\"";
    }
    linha += L'"';
    PROCESS_INFORMATION processo{};
    STARTUPINFOW inicio{};
    inicio.cb = sizeof(inicio);
    {
        const AmbienteTemporario ambienteLocal(variaveis);
        if (!CreateProcessW(cmd.c_str(), linha.data(), nullptr, nullptr, TRUE, 0, nullptr, pasta.c_str(), &inicio, &processo))
            throw runtime_error("Não foi possível iniciar o Apache Hop. Código " + to_string(GetLastError()));
    }
    CloseHandle(processo.hThread);
    WaitForSingleObject(processo.hProcess, INFINITE); // Espera o Hop terminar
    DWORD codigo = 1;
    GetExitCodeProcess(processo.hProcess, &codigo);
    CloseHandle(processo.hProcess);
    return static_cast<int>(codigo);
#else
    // Linux (nosso contêiner): cria um processo filho (fork), coloca as variáveis nele e troca pelo Hop (execv)
    Lista comando{paraUtf8(executavel)};
    comando.insert(comando.end(), argumentos.begin(), argumentos.end());
    vector<char*> argv;
    for (auto& argumento : comando) argv.push_back(argumento.data());
    argv.push_back(nullptr);
    const auto processo = fork();
    if (processo < 0) throw runtime_error("Não foi possível iniciar o Apache Hop");
    if (processo == 0) {
        for (const auto& [chave, valor] : variaveis) {
            if (valor.empty()) unsetenv(chave.c_str());
            else setenv(chave.c_str(), valor.c_str(), 1);
        }
        if (chdir(pasta.c_str()) == 0) execv(executavel.c_str(), argv.data());
        _exit(127);
    }
    // O processo pai espera o filho (Hop) terminar e pega o código de saída
    int status = 0;
    while (waitpid(processo, &status, 0) < 0) {
        if (errno != EINTR) throw runtime_error("Falha ao aguardar o Apache Hop");
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
#endif
}

} // namespace uni
