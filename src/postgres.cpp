#include "postgres.hpp"
#include <stdexcept>

namespace uni {

Postgres::Postgres(const Texto& dsn) : banco(PQconnectdb(dsn.c_str()), PQfinish) {
    if (!banco || PQstatus(banco.get()) != CONNECTION_OK)
        throw std::runtime_error("Não foi possível conectar ao PostgreSQL");
    if (PQsetClientEncoding(banco.get(), "UTF8") != 0)
        throw std::runtime_error("Não foi possível habilitar UTF-8 no PostgreSQL");
}

static void conferir(PGresult* resultado) {
    if (!resultado) throw std::runtime_error("O PostgreSQL não retornou um resultado");
    const auto estado = PQresultStatus(resultado);
    if (estado == PGRES_COMMAND_OK || estado == PGRES_TUPLES_OK || estado == PGRES_COPY_IN) return;
    const auto* msg = PQresultErrorField(resultado, PG_DIAG_MESSAGE_PRIMARY);
    throw std::runtime_error(msg ? msg : "O comando PostgreSQL falhou");
}

Postgres::Resultado Postgres::consultar(const Texto& comando, const Lista& argumentos) {
    PGresult* resultado = nullptr;
    if (argumentos.empty()) {
        resultado = PQexec(banco.get(), comando.c_str());
    } else {
        std::vector<const char*> valores;
        for (const auto& argumento : argumentos) valores.push_back(argumento.c_str());
        resultado = PQexecParams(banco.get(), comando.c_str(), static_cast<int>(valores.size()),
                                 nullptr, valores.data(), nullptr, nullptr, 0);
    }
    Resultado pronto(resultado, PQclear);
    conferir(pronto.get());
    return pronto;
}

void Postgres::executar(const Texto& comando, const Lista& argumentos) {
    consultar(comando, argumentos);
}

Json Postgres::linhas(const Texto& comando, const Lista& argumentos) {
    auto r = consultar(comando, argumentos);
    if (PQnfields(r.get()) != 1) throw std::runtime_error("A consulta deve retornar uma coluna JSON");
    auto dados = Json::array();
    for (int i = 0; i < PQntuples(r.get()); ++i) {
        dados.push_back(PQgetisnull(r.get(), i, 0) ? Json(nullptr) : Json::parse(PQgetvalue(r.get(), i, 0)));
    }
    return dados;
}

Texto Postgres::identificador(const Texto& nome) {
    const std::unique_ptr<char, decltype(&PQfreemem)> valor(
        PQescapeIdentifier(banco.get(), nome.c_str(), nome.size()), PQfreemem);
    if (!valor) throw std::runtime_error("Identificador SQL inválido");
    return valor.get();
}

Texto Postgres::literal(const Texto& entrada) {
    const std::unique_ptr<char, decltype(&PQfreemem)> valor(
        PQescapeLiteral(banco.get(), entrada.c_str(), entrada.size()), PQfreemem);
    if (!valor) throw std::runtime_error("Literal SQL inválido");
    return valor.get();
}

Json Postgres::executarCrud(const Modelo& modelo, const Operacao& op) {
    const auto& meta = modelo.tabela(op.tabela);
    modelo.conferirColunas(op.tabela, op.dados, false);
    if (op.acao != "inserir" && op.acao != "listar")
        modelo.conferirColunas(op.tabela, op.chave, true);
    const auto alvo = "universidade." + identificador(op.tabela);
    const auto converter = [&](const Texto& numero) {
        return "jsonb_populate_record(NULL::" + alvo + ", $" + numero + "::jsonb)";
    };
    Lista pk;
    Lista comparacoes;
    Lista colunas;
    Lista valores;
    Lista atribuicoes;
    for (const auto& campo : meta.pk) {
        const auto c = identificador(campo);
        pk.push_back(c);
        comparacoes.push_back("t." + c + " = (" + converter("1") + ")." + c);
    }
    const auto filtro = " WHERE " + juntar(comparacoes, " AND ");
    for (const auto& [campo, valor] : op.dados.items()) {
        const auto c = identificador(campo);
        colunas.push_back(c);
        valores.push_back("(" + converter("1") + ")." + c);
        atribuicoes.push_back(c + " = (" + converter("2") + ")." + c);
    }
    Texto consulta;
    Lista params;
    if (op.acao == "listar") {
        consulta = "SELECT row_to_json(t) FROM " + alvo + " t ORDER BY " + juntar(pk, ", ") + " LIMIT $1::int";
        params = {std::to_string(op.limite)};
    } else if (op.acao == "ler") {
        consulta = "SELECT row_to_json(t) FROM " + alvo + " t" + filtro;
        params = {op.chave.dump()};
    } else if (op.acao == "inserir") {
        consulta = "INSERT INTO " + alvo + " AS t (" + juntar(colunas, ", ") + ") VALUES (" +
                   juntar(valores, ", ") + ") RETURNING row_to_json(t)";
        params = {op.dados.dump()};
    } else if (op.acao == "atualizar") {
        consulta = "UPDATE " + alvo + " AS t SET " + juntar(atribuicoes, ", ") + filtro + " RETURNING row_to_json(t)";
        params = {op.chave.dump(), op.dados.dump()};
    } else {
        consulta = "DELETE FROM " + alvo + " AS t" + filtro + " RETURNING row_to_json(t)";
        params = {op.chave.dump()};
    }
    auto resultado = linhas(consulta, params);
    if (op.acao == "listar") {
        for (auto& linha : resultado) linha = omitirCamposPrivados(std::move(linha));
        return resultado;
    }
    return resultado.empty() ? Json(nullptr) : omitirCamposPrivados(resultado.front());
}

static Texto escaparCampoCopy(const Texto& campo) {
    Texto saida;
    for (const auto ch : campo) {
        switch (ch) {
            case '\\': saida += "\\\\"; break;
            case '\t': saida += "\\t"; break;
            case '\n': saida += "\\n"; break;
            case '\r': saida += "\\r"; break;
            default: saida += ch;
        }
    }
    return saida;
}

void Postgres::copiar(const Texto& comando,
                     const std::function<void(const std::function<void(const Lista&)>&)>& fornecer) {
    auto inicio = consultar(comando);
    if (PQresultStatus(inicio.get()) != PGRES_COPY_IN) throw std::runtime_error("COPY não iniciado");
    try {
        fornecer([&](const Lista& linha) {
            Lista campos;
            for (const auto& campo : linha) campos.push_back(escaparCampoCopy(campo));
            const auto dados = juntar(campos, "\t") + "\n";
            if (PQputCopyData(banco.get(), dados.data(), static_cast<int>(dados.size())) != 1)
                throw std::runtime_error("Falha no envio de linha ao PostgreSQL");
        });
    } catch (...) {
        PQputCopyEnd(banco.get(), "Falha durante extração");
        while (auto* resto = PQgetResult(banco.get())) PQclear(resto);
        throw;
    }
    if (PQputCopyEnd(banco.get(), nullptr) != 1) throw std::runtime_error("Não foi possível terminar COPY");
    Resultado fim(PQgetResult(banco.get()), PQclear);
    while (auto* resto = PQgetResult(banco.get())) PQclear(resto);
    conferir(fim.get());
}

Transacao::Transacao(Postgres& conexao, const Texto& inicio) : pg(conexao) { pg.executar(inicio); }
Transacao::~Transacao() {
    if (aberta) {
        try { pg.executar("ROLLBACK"); } catch (...) {}
    }
}
void Transacao::confirmar() {
    pg.executar("COMMIT");
    aberta = false;
}

Json iniciarPostgres(const Config& cfg) {
    Postgres pg(cfg.exigir("PG_DSN"));
    Transacao tx(pg);
    if (pg.linhas("SELECT to_json(to_regclass('universidade.usuario') IS NOT NULL)").front() == true)
        return "Esquema Universidade já instalado. Dados preservados.";
    pg.executar(lerArquivo(cfg.raiz / "sql" / "universidade.sql"));
    pg.executar(lerArquivo(cfg.raiz / "sql" / "01_sequencias.sql"));
    tx.confirmar();
    return "Esquema e dados originais instalados no PostgreSQL.";
}

std::map<Texto, Texto> obterParametrosPostgres(const Texto& dsn) {
    char* erro = nullptr;
    const std::unique_ptr<PQconninfoOption, decltype(&PQconninfoFree)> opcoes(
        PQconninfoParse(dsn.c_str(), &erro), PQconninfoFree);
    std::unique_ptr<char, decltype(&PQfreemem)> msg(erro, PQfreemem);
    if (!opcoes) throw std::runtime_error("String de conexão PostgreSQL inválida");
    std::map<Texto, Texto> parametros;
    for (auto* p = opcoes.get(); p->keyword; ++p)
        if (p->val) parametros.emplace(p->keyword, p->val);
    return parametros;
}

} // namespace uni
