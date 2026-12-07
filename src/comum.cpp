#include "comum.hpp"

#include <cstdlib>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#endif

namespace uni {

using namespace std;

Texto lerArquivo(const fs::path& arquivo) {
    ifstream entrada(arquivo, ifstream::binary);
    if (!entrada) throw runtime_error("Não foi possível ler " + paraUtf8(arquivo));
    ostringstream dados;
    dados << entrada.rdbuf();
    if (entrada.bad()) throw runtime_error("Erro de leitura em " + paraUtf8(arquivo));
    auto texto = dados.str();
    if (texto.starts_with("\xEF\xBB\xBF")) texto.erase(0, 3);
    return texto;
}

void gravarArquivo(const fs::path& arquivo, const Texto& dados) {
    ofstream saida(arquivo, ofstream::binary | ofstream::trunc);
    saida << dados;
    saida.close();
    if (!saida) throw runtime_error("Não foi possível gravar " + paraUtf8(arquivo));
}

Texto aparar(const Texto& texto) {
    const auto inicio = texto.find_first_not_of(" \t\r\n");
    if (inicio == Texto::npos) return {};
    return texto.substr(inicio, texto.find_last_not_of(" \t\r\n") - inicio + 1);
}

Texto paraUtf8(const fs::path& p) {
    const auto codificado = p.u8string();
    return {codificado.begin(), codificado.end()};
}

fs::path caminho(const Texto& texto) {
    return fs::path(u8string(texto.begin(), texto.end()));
}

Texto juntar(const Lista& partes, const Texto& separador) {
    Texto resultado;
    for (size_t i = 0; i < partes.size(); ++i) {
        if (i) resultado += separador;
        resultado += partes[i];
    }
    return resultado;
}

Texto ambiente(const Texto& chave) {
#ifdef _WIN32
    const auto nome = caminho(chave).wstring();
    const auto n = GetEnvironmentVariableW(nome.c_str(), nullptr, 0);
    if (!n) return {};
    wstring valor(n, L'\0');
    const auto usados = GetEnvironmentVariableW(nome.c_str(), valor.data(), n);
    if (!usados || usados >= n) return {};
    valor.resize(usados);
    return paraUtf8(fs::path(valor));
#else
    const auto* valor = getenv(chave.c_str());
    return valor ? valor : "";
#endif
}

Config::Config(fs::path pasta) : raiz(move(pasta)) {
    if (!fs::exists(raiz / ".env")) return;
    istringstream fonte(lerArquivo(raiz / ".env"));
    Texto linha;
    while (getline(fonte, linha)) {
        linha = aparar(linha);
        if (linha.empty() || linha.front() == '#') continue;
        const auto separador = linha.find('=');
        if (separador == Texto::npos) throw runtime_error("Linha inválida em .env");
        auto valor = aparar(linha.substr(separador + 1));
        if (valor.size() >= 2 && (valor.front() == '"' || valor.front() == '\'') &&
                valor.front() == valor.back()) {
            valor = valor.substr(1, valor.size() - 2);
        }
        valores[aparar(linha.substr(0, separador))] = move(valor);
    }
}

Texto Config::obter(const Texto& chave, const Texto& padrao) const {
    const auto valor = ambiente(chave);
    if (!valor.empty()) return valor;
    const auto item = valores.find(chave);
    if (item != valores.end()) return item->second;
    return padrao;
}

Texto Config::exigir(const Texto& chave) const {
    const auto valor = obter(chave);
    if (valor.empty()) throw runtime_error("Configure " + chave + " no arquivo .env");
    return valor;
}

Modelo::Modelo(const fs::path& raiz) {
    const auto base = Json::parse(lerArquivo(raiz / "dados" / "modelo.json"));
    for (const auto& [nome, definicao] : base.at("tabelas").items()) {
        tabelas.emplace(nome, Tabela{
            definicao.at("pk").get<Lista>(), definicao.at("propriedades"),
            definicao.at("obrigatorios").get<Lista>(),
            definicao.at("unicos").get<vector<Lista>>(), definicao.value("gerado", Texto{})
        });
    }
    for (const auto& ref : base.at("referencias")) {
        referencias.push_back({ref.at("filha"), ref.at("colunas"), ref.at("pai"), ref.at("apagar")});
    }
}

const Tabela& Modelo::tabela(const Texto& nome) const {
    const auto item = tabelas.find(nome);
    if (item == tabelas.end()) throw runtime_error("Tabela desconhecida: " + nome);
    return item->second;
}

void Modelo::conferirColunas(const Texto& nome, const Json& valores, bool chave) const {
    if (!valores.is_object()) throw runtime_error("Informe um objeto JSON");
    const auto& meta = tabela(nome);
    for (const auto& [coluna, valor] : valores.items()) {
        if (!meta.propriedades.contains(coluna)) throw runtime_error("Coluna desconhecida: " + coluna);
        if (chave && valor.is_null()) throw runtime_error("Uma chave primária não aceita NULL");
    }
    if (!chave) return;
    if (valores.size() == meta.pk.size()) {
        bool completa = true;
        for (const auto& coluna : meta.pk) completa = completa && valores.contains(coluna);
        if (completa) return;
    }
    throw runtime_error("Informe a chave completa: " + juntar(meta.pk, ", "));
}

Json omitirCamposPrivados(Json linha) {
    if (linha.is_object()) {
        linha.erase("_id");
        linha.erase("senha");
    }
    return linha;
}

Json selecionar(const Json& linha, const Lista& colunas) {
    auto selecionadas = Json::object();
    for (const auto& nome : colunas) selecionadas[nome] = linha.at(nome);
    return selecionadas;
}

} // namespace uni
