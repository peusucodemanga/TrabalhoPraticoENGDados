#include "ufs.hpp"

#include <curl/curl.h>
#include <openssl/sha.h>
#include <unicode/locid.h>
#include <unicode/normalizer2.h>
#include <unicode/uchar.h>
#include <unicode/unistr.h>
#include <fstream>
#include <memory>
#include <set>
#include <stdexcept>

namespace uni {

using namespace std;

// Mapeamento dos csvs por texto
static const map<Texto, Lista> colunasUfs = {
    {"unidades", {"id_unidade", "nome", "sigla", "sigla_academica"}},
    {"componentes", {"nivel", "codigo", "nome", "departamento", "cr_total"}},
    {"docentes", {"nome", "tipo_jornada_trabalho", "formacao", "lotacao"}},
    {"turmas", {"codigo_componente", "codigo_turma", "campus_turma", "local", "ano", "periodo",
        "data_inicio", "data_fim", "docentes", "descricao_horario", "matriculados", "tipo",
        "situacao_turma", "modalidade_educacao"}},
};

// Listar arquivos ufs
vector<ArquivoUfs> listarArquivosUfs() {
    vector<ArquivoUfs> lista;
    // Monta o link de download de cada CSV no portal de dados da UFS
    const auto incluir = [&](Texto nome, Texto tipo, Texto ano, const Texto& dataset, const Texto& recurso) {
        lista.push_back({move(nome), move(tipo), move(ano),
            "https://dados.ufs.br/dataset/" + dataset + "/resource/" + recurso + "/download/" + recurso + ".csv"});
    };
    incluir("unidades", "unidades", "", "unidades_academicas", "uni-csv-unidades-academicas-da-ufs");
    incluir("componentes", "componentes", "", "componentes_curriculares", "com-csv-componentes-curriculares-da-ufs");
    incluir("docentes", "docentes", "", "docentes", "doc-csv-docentes-da-ufs");
    // Um arquivo de turmas pra cada ano, de 2020 a 2026 (3 + 7 = 10 arquivos)
    for (int ano = 2020; ano <= 2026; ++ano) {
        const auto anoTexto = to_string(ano);
        incluir("turmas-" + anoTexto, "turmas", anoTexto, "turmas", "tur-csv-turmas-de-" + anoTexto);
    }
    return lista;
}

// Classe pra ler o CSV, feita na mão pra tratar campo entre aspas (que pode ter vírgula e quebra de linha dentro)
class LeitorCsv {
    ifstream entrada;

public:
    // Abre o arquivo, se não existir pede pra rodar o baixar-ufs antes
    explicit LeitorCsv(const fs::path& arquivo) : entrada(arquivo, ifstream::binary) {
        if (!entrada) throw runtime_error("Arquivo ausente: " + paraUtf8(arquivo.filename()) +
                                                ". Execute baixar-ufs");
    }

    // Lê uma linha (registro) do CSV, caractere por caractere, separando os campos
    // Retorna false quando o arquivo acabou
    bool lerRegistro(Lista& linha) {
        linha.clear();
        Texto campo;
        bool escapado = false; // Estamos dentro de aspas?
        bool iniciou = false;
        bool fechouAspas = false;
        for (int ch; (ch = entrada.get()) != EOF;) {
            iniciou = true;
            // Dentro de aspas, tudo vale como texto, e "" vira uma aspa só
            if (escapado) {
                if (ch != '"') campo += static_cast<char>(ch);
                else if (entrada.peek() == '"') {
                    entrada.get();
                    campo += '"';
                } else {
                    escapado = false;
                    fechouAspas = true;
                }
            // Fora das aspas, vírgula fecha o campo e quebra de linha fecha o registro
            } else if (ch == ',' || ch == '\n' || ch == '\r') {
                linha.push_back(move(campo));
                campo.clear();
                fechouAspas = false;
                if (ch != ',') {
                    if (ch == '\r' && entrada.peek() == '\n') entrada.get();
                    return true;
                }
            } else if (ch == '"' && campo.empty() && !fechouAspas) {
                escapado = true;
            } else {
                if (fechouAspas) throw runtime_error("Conteúdo inválido após aspas no CSV");
                campo += static_cast<char>(ch);
            }
        }
        if (entrada.bad() || escapado) throw runtime_error("CSV truncado ou inválido");
        if (iniciou) linha.push_back(move(campo));
        return iniciou;
    }

    // Lê a primeira linha (cabeçalho) e descobre em qual posição está cada coluna
    map<Texto, size_t> lerCabecalho(const ArquivoUfs& arquivo, size_t& totalColunas) {
        Lista topo;
        if (!lerRegistro(topo) || topo.empty()) throw runtime_error("CSV vazio: " + arquivo.nome);
        if (topo.front().starts_with("\xEF\xBB\xBF")) topo.front().erase(0, 3); // Tira o BOM do UTF-8, se tiver
        map<Texto, size_t> posicoes;
        for (size_t i = 0; i < topo.size(); ++i) posicoes.emplace(topo[i], i);
        // Confere se todas as colunas que a gente usa estão no arquivo
        for (const auto& nome : colunasUfs.at(arquivo.tipo))
            if (!posicoes.contains(nome)) throw runtime_error("Campo " + nome + " ausente em " + arquivo.nome);
        totalColunas = topo.size();
        return posicoes;
    }
};

// Diz se o caractere é algum tipo de espaço (inclusive os espaços "estranhos" do Unicode)
static bool ehEspacoUnicode(UChar32 ponto) {
    return u_isUWhiteSpace(ponto) || (ponto >= 0x1C && ponto <= 0x1F);
}

// Tira os espaços do começo e do fim do texto (tipo um trim)
static Texto apararTextoUfs(const Texto& valor) {
    const auto texto = icu::UnicodeString::fromUTF8(valor);
    int32_t inicio = 0;
    int32_t fim = texto.length();
    while (inicio < fim && ehEspacoUnicode(texto.char32At(inicio))) {
        inicio = texto.moveIndex32(inicio, 1);
    }
    while (fim > inicio) {
        const auto anterior = texto.moveIndex32(fim, -1);
        if (!ehEspacoUnicode(texto.char32At(anterior))) break;
        fim = anterior;
    }
    Texto resultado;
    texto.tempSubStringBetween(inicio, fim).toUTF8String(resultado);
    return resultado;
}

// Normaliza um nome pra conseguir comparar: tudo maiúsculo, sem acento e com um espaço só entre as palavras
// Ex: "  Departamento de  Computação" vira "DEPARTAMENTO DE COMPUTACAO"
// É isso que usamos pra casar departamento e professor entre CSVs diferentes
static Texto normalizarNome(const Texto& valor) {
    UErrorCode erro = U_ZERO_ERROR;
    const auto* normalizador = icu::Normalizer2::getNFKDInstance(erro);
    auto original = icu::UnicodeString::fromUTF8(valor);
    original.toUpper(icu::Locale::getRoot()); // Deixa maiúsculo
    icu::UnicodeString decomposto;
    // Separa a letra do acento ("Ã" vira "A" + "~"), pra depois jogar o acento fora
    if (U_SUCCESS(erro)) normalizador->normalize(original, decomposto, erro);
    if (U_FAILURE(erro)) throw runtime_error("Falha ao normalizar texto UTF-8");
    icu::UnicodeString limpo;
    bool espaco = false;
    for (int32_t i = 0; i < decomposto.length();) {
        const auto ponto = decomposto.char32At(i);
        i += U16_LENGTH(ponto);
        if (u_getCombiningClass(ponto)) continue; // É acento, pula
        // Vários espaços seguidos viram um só (e some no começo)
        if (ehEspacoUnicode(ponto)) {
            espaco = !limpo.isEmpty();
            continue;
        }
        if (espaco) limpo.append(static_cast<UChar32>(' '));
        espaco = false;
        limpo.append(ponto);
    }
    Texto resultado;
    limpo.toUTF8String(resultado);
    return resultado;
}

// Calcula o hash SHA-256 de um texto e devolve em hexadecimal
// Usamos pra criar o identificador das turmas da UFS e a assinatura dos CSVs
static Texto calcularHash(const Texto& texto) {
    unsigned char resumo[SHA256_DIGEST_LENGTH];
    SHA256(reinterpret_cast<const unsigned char*>(texto.data()), texto.size(), resumo);
    const Texto alfabeto = "0123456789abcdef";
    Texto hex;
    for (auto byte : resumo) {
        hex += alfabeto[byte >> 4];
        hex += alfabeto[byte & 15];
    }
    return hex;
}

// Assinatura (SHA-256) do conteúdo dos 10 CSVs da UFS.
// A extração compara com a assinatura guardada em stg.ufs_versao: se for igual,
// os CSVs não mudaram e não precisam ser reenviados ao banco analítico.
// Altere FORMATO_STG_UFS sempre que lerLinhasUfs passar a gerar o JSON de outro jeito,
// para forçar o reenvio na próxima carga.
Texto assinaturaArquivosUfs(const Config& cfg) {
    static const Texto FORMATO_STG_UFS = "stg.ufs v1";
    Texto partes = FORMATO_STG_UFS;
    for (const auto& arquivo : listarArquivosUfs()) {
        const auto conteudo = lerArquivo(cfg.raiz / "dados" / caminho(arquivo.nome + ".csv"));
        partes += "\n" + arquivo.nome + ":" + calcularHash(conteudo);
    }
    return calcularHash(partes);
}

// A coluna "docentes" das turmas vem com os nomes separados por vírgula
// Aqui quebramos e montamos um objeto {nome normalizado: nome original}
static Json lerDocentes(const Texto& lista) {
    auto professores = Json::object();
    size_t inicio = 0;
    while (inicio <= lista.size()) {
        const auto fim = lista.find(',', inicio);
        const auto n = apararTextoUfs(lista.substr(inicio, fim - inicio));
        if (!n.empty()) professores[normalizarNome(n)] = n; // A chave normalizada é a referência do professor
        if (fim == Texto::npos) break;
        inicio = fim + 1;
    }
    return professores;
}

// Lê um CSV da UFS linha por linha, transforma cada linha num JSON e manda pro "receber"
// (lá no integracao.cpp, o receber é quem joga a linha no COPY do stg.ufs)
// Retorna quantas linhas foram lidas
size_t lerLinhasUfs(const Config& cfg, const ArquivoUfs& arquivo,
                        const function<void(size_t, const Json&)>& receber) {
    LeitorCsv leitor(cfg.raiz / "dados" / caminho(arquivo.nome + ".csv"));
    size_t totalColunas = 0;
    const auto posicoes = leitor.lerCabecalho(arquivo, totalColunas);
    const auto& colunas = colunasUfs.at(arquivo.tipo); // Só as colunas que interessam pra esse tipo de arquivo
    Lista registro;
    map<Texto, int> ocorrencias;
    size_t numero = 0;
    while (leitor.lerRegistro(registro)) {
        if (registro.size() == 1 && registro.front().empty()) continue; // Pula linha em branco
        ++numero;
        if (registro.size() != totalColunas)
            throw runtime_error("Quantidade de campos inválida em " + arquivo.nome + ", linha " + to_string(numero));
        // Monta o JSON só com as colunas que usamos, já sem espaços sobrando
        auto dados = Json::object();
        for (const auto& coluna : colunas) dados[coluna] = apararTextoUfs(registro[posicoes.at(coluna)]);
        // Cada tipo de arquivo ganha uns campos extras, já normalizados, que as views usam depois
        if (arquivo.tipo == "unidades") {
            // Unidades: lista de apelidos (nome, sigla e sigla acadêmica normalizados), usada na ufs_unidade_alias
            set<Texto> aliases;
            for (const auto* campo : {"nome", "sigla", "sigla_academica"}) {
                const auto normal = normalizarNome(dados.at(campo));
                if (!normal.empty()) aliases.insert(normal);
            }
            dados["aliases"] = aliases;
        } else if (arquivo.tipo == "componentes") {
            // Disciplinas: nome do departamento normalizado
            dados["depto_norm"] = normalizarNome(dados.at("departamento"));
        } else if (arquivo.tipo == "docentes") {
            // Docentes: nome e lotação normalizados (o nome vira a referência do professor, já que não tem matrícula)
            dados["nome_norm"] = normalizarNome(dados.at("nome"));
            dados["depto_norm"] = normalizarNome(dados.at("lotacao"));
        } else {
            // Turmas: confere se o ano da linha bate com o ano do arquivo
            if (dados.at("ano") != arquivo.ano)
                throw runtime_error("Ano incompatível com " + arquivo.nome + ", linha " + to_string(numero));
            // O CSV de turmas não tem um id, então criamos um: hash das colunas que identificam a turma
            // (tiramos matriculados, situação e docentes, que podem mudar sem a turma ser outra)
            Lista identidade;
            for (const auto& coluna : colunas) {
                if (coluna != "matriculados" && coluna != "situacao_turma" && coluna != "docentes")
                    identidade.push_back(dados.at(coluna).dump());
            }
            const auto digest = calcularHash("[" + juntar(identidade, ", ") + "]");
            // Se duas linhas derem o mesmo hash, o contador no final (":1", ":2"...) diferencia elas
            dados["turma_ref"] = digest + ":" + to_string(++ocorrencias[digest]);
            dados["professores"] = lerDocentes(dados.at("docentes"));
        }
        receber(numero, dados); // Manda a linha pronta
    }
    return numero;
}

// Função que o curl chama a cada pedaço baixado, a gente só escreve o pedaço no arquivo
static size_t receberDownload(char* dados, size_t largura, size_t quantidade, void* destino) noexcept {
    auto& saida = *static_cast<ofstream*>(destino);
    const auto tamanho = largura * quantidade;
    saida.write(dados, static_cast<streamsize>(tamanho));
    return saida ? tamanho : 0;
}

// Comando baixar-ufs: baixa os 10 CSVs do portal da UFS pra pasta dados/
Json baixarArquivosUfs(const Config& cfg) {
    const auto pasta = cfg.raiz / "dados";
    fs::create_directories(pasta);
    auto arquivos = Json::object();
    const unique_ptr<CURL, decltype(&curl_easy_cleanup)> cliente(curl_easy_init(), curl_easy_cleanup);
    if (!cliente) throw runtime_error("Não foi possível iniciar a biblioteca de download");
    auto* requisicao = cliente.get();
    // Configurações do download: segue redirecionamento, falha em erro HTTP e tem tempo limite
    curl_easy_setopt(requisicao, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(requisicao, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(requisicao, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(requisicao, CURLOPT_TIMEOUT, 90L);
    curl_easy_setopt(requisicao, CURLOPT_WRITEFUNCTION, receberDownload);
    const auto certificados = cfg.obter("CURL_CA_BUNDLE");
    if (!certificados.empty()) curl_easy_setopt(requisicao, CURLOPT_CAINFO, certificados.c_str());
#ifdef _WIN32
    else curl_easy_setopt(requisicao, CURLOPT_SSL_OPTIONS, CURLSSLOPT_NATIVE_CA);
#endif
    for (const auto& arquivo : listarArquivosUfs()) {
        // Baixa primeiro pra um arquivo temporário (.part), pra não estragar o CSV antigo se o download falhar
        const auto temp = pasta / caminho(arquivo.nome + ".part");
        const auto destino = pasta / caminho(arquivo.nome + ".csv");
        try {
            ofstream saida(temp, ofstream::binary | ofstream::trunc);
            if (!saida) throw runtime_error("Não foi possível escrever na pasta de dados");
            curl_easy_setopt(requisicao, CURLOPT_URL, arquivo.endereco.c_str());
            curl_easy_setopt(requisicao, CURLOPT_WRITEDATA, &saida);
            const auto status = curl_easy_perform(requisicao);
            saida.close();
            if (status != CURLE_OK) throw runtime_error("Download de " + arquivo.nome + ": " +
                                                              curl_easy_strerror(status));
            if (!saida) throw runtime_error("Falha ao gravar " + arquivo.nome);
            // Confere se o cabeçalho tem as colunas que a gente precisa antes de aceitar o arquivo
            {
                LeitorCsv leitor(temp);
                size_t totalColunas = 0;
                leitor.lerCabecalho(arquivo, totalColunas);
            }
            fs::rename(temp, destino); // Deu tudo certo, troca o .part pelo .csv
        } catch (...) {
            // Deu erro, apaga o temporário e repassa o erro
            error_code ignorar;
            fs::remove(temp, ignorar);
            throw;
        }
        arquivos[arquivo.nome] = arquivo.endereco;
    }
    return arquivos;
}

} // namespace uni
