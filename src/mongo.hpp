#pragma once

#include "comum.hpp"
#include <mongoc/mongoc.h>
#include <memory>
#include <set>

namespace uni {

using std::set;
using std::unique_ptr;

// gerencia a conexão, o esquema, as transações e o CRUD no MongoDB
class Mongo {
    // aliases RAII para liberar os recursos do driver automaticamente
    using Cliente = unique_ptr<mongoc_client_t, decltype(&mongoc_client_destroy)>;
    using Colecao = unique_ptr<mongoc_collection_t, decltype(&mongoc_collection_destroy)>;
    using Documento = unique_ptr<bson_t, decltype(&bson_destroy)>;
    const Modelo& modelo;
    Cliente cliente;
    Texto banco;
    mongoc_client_session_t* sessao = nullptr;

    //// operações internas de acesso, transação, validação e integridade referencial
    Colecao abrirColecao(const Texto& nome);
    Documento opcoes(const Json& configuracao);
    void escrever(const Texto& nome, const Texto& acao, const Json& filtro, const Json& valores, bool todas = false, bool criar = false);
    void executarComando(const nlohmann::ordered_json& comando);
    Json executarTransacao(const function<Json()>& acao);
    Json ajustarTipos(const Texto& tabela, Json linha) const;
    void conferirReferencias(const Texto& tabela, const Json& linha);
    void ajustarReferencias(const Texto& tabela, const Json& anterior, const Json& novo);
    void avancarContador(const Texto& tabela, const Json& valor);
    Json proximoIdentificador(const Texto& tabela);
    void configurarColecoes();

public:
    Mongo(const Config& cfg, const Modelo& modelo);
    // lista os nomes das coleções existentes no banco
    set<Texto> listarColecoes();
    // executa leituras consistentes em snapshot
    void lerInstantaneo(const function<void()>& acao);
    Json buscar(const Texto& nome, const Json& filtro = Json::object(), const Json& configuracao = Json::object());
    // executa inserir, ler, listar, atualizar e excluir
    Json executarCrud(const Operacao& op);
    // cria o esquema e importa os dados iniciais
    Json importar(const map<Texto, Json>& dados);
};

// extrai as tabelas do PostgreSQL e faz a carga inicial no MongoDB
Json iniciarMongo(const Config& cfg, const Modelo& modelo);

} // namespace uni
