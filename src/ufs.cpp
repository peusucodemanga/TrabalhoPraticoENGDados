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

static const map<Texto, Lista> colunasUfs = {
    {"unidades", {"id_unidade", "nome", "sigla", "sigla_academica"}},
    {"componentes", {"nivel", "codigo", "nome", "departamento", "cr_total"}},
    {"docentes", {"nome", "tipo_jornada_trabalho", "formacao", "lotacao"}},
    {"turmas", {"codigo_componente", "codigo_turma", "campus_turma", "local", "ano", "periodo",
        "data_inicio", "data_fim", "docentes", "descricao_horario", "matriculados", "tipo",
        "situacao_turma", "modalidade_educacao"}},
};

vector<ArquivoUfs> listarArquivosUfs() {
    vector<ArquivoUfs> lista;
    const auto incluir = [&](Texto nome, Texto tipo, Texto ano, const Texto& dataset, const Texto& recurso) {
        lista.push_back({move(nome), move(tipo), move(ano),
            "https://dados.ufs.br/dataset/" + dataset + "/resource/" + recurso + "/download/" + recurso + ".csv"});
    };
    incluir("unidades", "unidades", "", "unidades_academicas", "uni-csv-unidades-academicas-da-ufs");
    incluir("componentes", "componentes", "", "componentes_curriculares", "com-csv-componentes-curriculares-da-ufs");
    incluir("docentes", "docentes", "", "docentes", "doc-csv-docentes-da-ufs");
    for (int ano = 2020; ano <= 2026; ++ano) {
        const auto anoTexto = to_string(ano);
        incluir("turmas-" + anoTexto, "turmas", anoTexto, "turmas", "tur-csv-turmas-de-" + anoTexto);
    }
    return lista;
}

class LeitorCsv {
    ifstream entrada;

public:
    explicit LeitorCsv(const fs::path& arquivo) : entrada(arquivo, ios::binary) {
        if (!entrada) throw runtime_error("Arquivo ausente: " + paraUtf8(arquivo.filename()) +
                                                ". Execute baixar-ufs");
    }

    bool lerRegistro(Lista& linha) {
        linha.clear();
        Texto campo;
        bool escapado = false;
        bool iniciou = false;
        bool fechouAspas = false;
        for (int ch; (ch = entrada.get()) != EOF;) {
            iniciou = true;
            if (escapado) {
                if (ch != '"') campo += static_cast<char>(ch);
                else if (entrada.peek() == '"') {
                    entrada.get();
                    campo += '"';
                } else {
                    escapado = false;
                    fechouAspas = true;
                }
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

    map<Texto, size_t> lerCabecalho(const ArquivoUfs& arquivo, size_t& totalColunas) {
        Lista topo;
        if (!lerRegistro(topo) || topo.empty()) throw runtime_error("CSV vazio: " + arquivo.nome);
        if (topo.front().starts_with("\xEF\xBB\xBF")) topo.front().erase(0, 3);
        map<Texto, size_t> posicoes;
        for (size_t i = 0; i < topo.size(); ++i) posicoes.emplace(topo[i], i);
        for (const auto& nome : colunasUfs.at(arquivo.tipo))
            if (!posicoes.contains(nome)) throw runtime_error("Campo " + nome + " ausente em " + arquivo.nome);
        totalColunas = topo.size();
        return posicoes;
    }
};

static bool ehEspacoUnicode(UChar32 ponto) {
    return u_isUWhiteSpace(ponto) || (ponto >= 0x1C && ponto <= 0x1F);
}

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

static Texto normalizarNome(const Texto& valor) {
    UErrorCode erro = U_ZERO_ERROR;
    const auto* normalizador = icu::Normalizer2::getNFKDInstance(erro);
    auto original = icu::UnicodeString::fromUTF8(valor);
    original.toUpper(icu::Locale::getRoot());
    icu::UnicodeString decomposto;
    if (U_SUCCESS(erro)) normalizador->normalize(original, decomposto, erro);
    if (U_FAILURE(erro)) throw runtime_error("Falha ao normalizar texto UTF-8");
    icu::UnicodeString limpo;
    bool espaco = false;
    for (int32_t i = 0; i < decomposto.length();) {
        const auto ponto = decomposto.char32At(i);
        i += U16_LENGTH(ponto);
        if (u_getCombiningClass(ponto)) continue;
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

static Json lerDocentes(const Texto& lista) {
    auto professores = Json::object();
    size_t inicio = 0;
    while (inicio <= lista.size()) {
        const auto fim = lista.find(',', inicio);
        const auto n = apararTextoUfs(lista.substr(inicio, fim - inicio));
        if (!n.empty()) professores[normalizarNome(n)] = n;
        if (fim == Texto::npos) break;
        inicio = fim + 1;
    }
    return professores;
}

size_t lerLinhasUfs(const Config& cfg, const ArquivoUfs& arquivo,
                        const function<void(size_t, const Json&)>& receber) {
    LeitorCsv leitor(cfg.raiz / "dados" / caminho(arquivo.nome + ".csv"));
    size_t totalColunas = 0;
    const auto posicoes = leitor.lerCabecalho(arquivo, totalColunas);
    const auto& colunas = colunasUfs.at(arquivo.tipo);
    Lista registro;
    map<Texto, int> ocorrencias;
    size_t numero = 0;
    while (leitor.lerRegistro(registro)) {
        if (registro.size() == 1 && registro.front().empty()) continue;
        ++numero;
        if (registro.size() != totalColunas)
            throw runtime_error("Quantidade de campos inválida em " + arquivo.nome + ", linha " + to_string(numero));
        auto dados = Json::object();
        for (const auto& coluna : colunas) dados[coluna] = apararTextoUfs(registro[posicoes.at(coluna)]);
        if (arquivo.tipo == "unidades") {
            set<Texto> aliases;
            for (const auto* campo : {"nome", "sigla", "sigla_academica"}) {
                const auto normal = normalizarNome(dados.at(campo));
                if (!normal.empty()) aliases.insert(normal);
            }
            dados["aliases"] = aliases;
        } else if (arquivo.tipo == "componentes") {
            dados["depto_norm"] = normalizarNome(dados.at("departamento"));
        } else if (arquivo.tipo == "docentes") {
            dados["nome_norm"] = normalizarNome(dados.at("nome"));
            dados["depto_norm"] = normalizarNome(dados.at("lotacao"));
        } else {
            if (dados.at("ano") != arquivo.ano)
                throw runtime_error("Ano incompatível com " + arquivo.nome + ", linha " + to_string(numero));
            Lista identidade;
            for (const auto& coluna : colunas) {
                if (coluna != "matriculados" && coluna != "situacao_turma" && coluna != "docentes")
                    identidade.push_back(dados.at(coluna).dump());
            }
            const auto digest = calcularHash("[" + juntar(identidade, ", ") + "]");
            dados["turma_ref"] = digest + ":" + to_string(++ocorrencias[digest]);
            dados["professores"] = lerDocentes(dados.at("docentes"));
        }
        receber(numero, dados);
    }
    return numero;
}

static size_t receberDownload(char* dados, size_t largura, size_t quantidade, void* destino) noexcept {
    auto& saida = *static_cast<ofstream*>(destino);
    const auto tamanho = largura * quantidade;
    saida.write(dados, static_cast<streamsize>(tamanho));
    return saida ? tamanho : 0;
}

Json baixarArquivosUfs(const Config& cfg) {
    const auto pasta = cfg.raiz / "dados";
    fs::create_directories(pasta);
    auto arquivos = Json::object();
    const unique_ptr<CURL, decltype(&curl_easy_cleanup)> cliente(curl_easy_init(), curl_easy_cleanup);
    if (!cliente) throw runtime_error("Não foi possível iniciar a biblioteca de download");
    auto* requisicao = cliente.get();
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
        const auto temp = pasta / caminho(arquivo.nome + ".part");
        const auto destino = pasta / caminho(arquivo.nome + ".csv");
        try {
            ofstream saida(temp, ios::binary | ios::trunc);
            if (!saida) throw runtime_error("Não foi possível escrever na pasta de dados");
            curl_easy_setopt(requisicao, CURLOPT_URL, arquivo.endereco.c_str());
            curl_easy_setopt(requisicao, CURLOPT_WRITEDATA, &saida);
            const auto status = curl_easy_perform(requisicao);
            saida.close();
            if (status != CURLE_OK) throw runtime_error("Download de " + arquivo.nome + ": " +
                                                              curl_easy_strerror(status));
            if (!saida) throw runtime_error("Falha ao gravar " + arquivo.nome);
            {
                LeitorCsv leitor(temp);
                size_t totalColunas = 0;
                leitor.lerCabecalho(arquivo, totalColunas);
            }
            fs::rename(temp, destino);
        } catch (...) {
            error_code ignorar;
            fs::remove(temp, ignorar);
            throw;
        }
        arquivos[arquivo.nome] = arquivo.endereco;
    }
    return arquivos;
}

} // namespace uni
