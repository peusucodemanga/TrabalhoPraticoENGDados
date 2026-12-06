#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace uni {

using std::function;
using std::map;
using std::string;
using std::vector;

namespace fs = std::filesystem;
using Json = nlohmann::json;
using Texto = string;
using Lista = vector<Texto>;

Texto lerArquivo(const fs::path& arquivo);
Texto aparar(const Texto& texto);
Texto paraUtf8(const fs::path& caminho);
fs::path caminho(const Texto& texto);
void gravarArquivo(const fs::path& arquivo, const Texto& dados);
Texto juntar(const Lista& partes, const Texto& separador);
Texto ambiente(const Texto& chave);

class Config {
public:
    explicit Config(fs::path pasta);
    Texto obter(const Texto& chave, const Texto& padrao = {}) const;
    Texto exigir(const Texto& chave) const;
    const fs::path raiz;
private:
    map<Texto, Texto> valores;
};

struct Tabela {
    Lista pk;
    Json propriedades;
    Lista obrigatorios;
    vector<Lista> unicos;
    Texto gerado;
};

struct Referencia {
    Texto filha;
    Lista colunas;
    Texto pai;
    Texto apagar;
};

class Modelo {
public:
    explicit Modelo(const fs::path& raiz);
    map<Texto, Tabela> tabelas;
    vector<Referencia> referencias;
    const Tabela& tabela(const Texto& nome) const;
    void conferirColunas(const Texto& tabela, const Json& valores, bool chave) const;
};

struct Operacao {
    Texto tabela;
    Texto acao;
    Json chave = Json::object();
    Json dados = Json::object();
    int limite = 20;
};

Json omitirCamposPrivados(Json linha);
Json selecionar(const Json& linha, const Lista& colunas);

using Crud = function<Json(const Operacao&)>;

} // namespace uni
