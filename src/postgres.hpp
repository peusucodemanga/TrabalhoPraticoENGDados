#pragma once

#include "comum.hpp"
#include <libpq-fe.h>
#include <memory>

namespace uni {

using namespace std;

// fazendo uma classe do postgres para que eu possa exportar as funcoes para fora junto com variaveis padrado
// como pg por exemplo 
class Postgres {
    using Conexao = unique_ptr<PGconn, decltype(&PQfinish)>;
    using Resultado = unique_ptr<PGresult, decltype(&PQclear)>;
    Conexao banco;
    Resultado consultar(const Texto& comando, const Lista& argumentos = {});
public:
    explicit Postgres(const Texto& dsn);
    void executar(const Texto& comando, const Lista& argumentos = {});
    Json linhas(const Texto& comando, const Lista& argumentos = {});
    Texto identificador(const Texto& nome);
    Texto literal(const Texto& valor);
    Json executarCrud(const Modelo& modelo, const Operacao& op);
    void copiar(const Texto& comando, const function<void(const function<void(const Lista&)>&)>& fornecer);
};

class Transacao {
    Postgres& pg;
    bool aberta = true;
public:
    explicit Transacao(Postgres& pg, const Texto& inicio = "BEGIN");
    ~Transacao();
    void confirmar();
    Transacao(const Transacao&) = delete;
    Transacao& operator=(const Transacao&) = delete;
};

Json iniciarPostgres(const Config& cfg);
map<Texto, Texto> obterParametrosPostgres(const Texto& dsn);

} // namespace uni
