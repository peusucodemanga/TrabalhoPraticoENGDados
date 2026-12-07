#include "postgres.hpp"
#include <stdexcept>

namespace uni {

using namespace std;

//tentando conectar no banco utilizando o .env 
Postgres::Postgres(const Texto& dsn) : banco(PQconnectdb(dsn.c_str()), PQfinish) {
    if (!banco || PQstatus(banco.get()) != CONNECTION_OK)
        throw runtime_error("Não foi possível conectar ao PostgreSQL");
    if (PQsetClientEncoding(banco.get(), "UTF8") != 0)
        throw runtime_error("Não foi possível habilitar UTF-8 no PostgreSQL");
}

//checagem que eu faço pos operacoes do crud 
static void conferir(PGresult* resultado) {
    if (!resultado) throw runtime_error("O PostgreSQL não retornou um resultado");
    const auto estado = PQresultStatus(resultado);
    if (estado == PGRES_COMMAND_OK || estado == PGRES_TUPLES_OK || estado == PGRES_COPY_IN) return;
    const auto* msg = PQresultErrorField(resultado, PG_DIAG_MESSAGE_PRIMARY);
    throw runtime_error(msg ? msg : "O comando PostgreSQL falhou");
}

//executa um comando sql e se o argumento estiver vazio eu so uso PQexec
Postgres::Resultado Postgres::consultar(const Texto& comando, const Lista& argumentos) {
    PGresult* resultado = nullptr;
    if (argumentos.empty()) {
        resultado = PQexec(banco.get(), comando.c_str());
    } else {
        vector<const char*> valores;
        for (const auto& argumento : argumentos) valores.push_back(argumento.c_str());
        resultado = PQexecParams(banco.get(), comando.c_str(), static_cast<int>(valores.size()),
                                 nullptr, valores.data(), nullptr, nullptr, 0);
    }
    Resultado pronto(resultado, PQclear);
    conferir(pronto.get());
    return pronto;
}

// serve para comandos cujo efeito importa, como um UPDATE ou CREATE TABLE
void Postgres::executar(const Texto& comando, const Lista& argumentos) {
    consultar(comando, argumentos);
}

// exige que a consulta retorne exatamente uma coluna. Lê essa coluna em cada linha, interpreta o conteúdo como JSON e devolve um array JSON
Json Postgres::linhas(const Texto& comando, const Lista& argumentos) {
    auto r = consultar(comando, argumentos);
    if (PQnfields(r.get()) != 1) throw runtime_error("A consulta deve retornar uma coluna JSON");
    auto dados = Json::array();
    for (int i = 0; i < PQntuples(r.get()); ++i) {
        dados.push_back(PQgetisnull(r.get(), i, 0) ? Json(nullptr) : Json::parse(PQgetvalue(r.get(), i, 0)));
    }
    return dados;
}

// so colocando identificadores sql tipo, entra turma e vira "turma"
Texto Postgres::identificador(const Texto& nome) {
    const unique_ptr<char, decltype(&PQfreemem)> valor(
        PQescapeIdentifier(banco.get(), nome.c_str(), nome.size()), PQfreemem);
    if (!valor) throw runtime_error("Identificador SQL inválido");
    return valor.get();
}

//mesma coisa da função de cima mas com literais. D'Ávila vira 'D''Ávila'
Texto Postgres::literal(const Texto& entrada) {
    const unique_ptr<char, decltype(&PQfreemem)> valor(
        PQescapeLiteral(banco.get(), entrada.c_str(), entrada.size()), PQfreemem);
    if (!valor) throw runtime_error("Literal SQL inválido");
    return valor.get();
}

//parte mais importante do codigo, eh aqui que a construção do comando sql do crud é feita. eu recebo a 
//operacao por um tipo Operacao e a partir dele eu faço e construo a string para enviar pro sql

//o tipo Operacao esta no comum.hpp, ele eh usado em um monte de lugares mas principalmente aqui e no mongodb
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

    //olhando agora com mais calma eu percebi que um switch case ia ficar mais elegante mas nao tem problema!
    // de qualquer forma é nessa parte que a selecao e construcao da string é feita
    if (op.acao == "listar") {
        consulta = "SELECT row_to_json(t) FROM " + alvo + " t ORDER BY " + juntar(pk, ", ") + " LIMIT $1::int";
        params = {to_string(op.limite)};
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
        for (auto& linha : resultado) linha = omitirCamposPrivados(move(linha));
        return resultado;
    }

    //retornando o resultado em json
    return resultado.empty() ? Json(nullptr) : omitirCamposPrivados(resultado.front());
}

//limpeza basica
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

//copia dos valores do comando mas com mudanca de formatacao como uma quebra de linha
void Postgres::copiar(const Texto& comando,
                     const function<void(const function<void(const Lista&)>&)>& fornecer) {
    auto inicio = consultar(comando);
    if (PQresultStatus(inicio.get()) != PGRES_COPY_IN) throw runtime_error("COPY não iniciado");
    try {
        fornecer([&](const Lista& linha) {
            Lista campos;
            for (const auto& campo : linha) campos.push_back(escaparCampoCopy(campo));
            const auto dados = juntar(campos, "\t") + "\n";
            if (PQputCopyData(banco.get(), dados.data(), static_cast<int>(dados.size())) != 1)
                throw runtime_error("Falha no envio de linha ao PostgreSQL");
        });
    } catch (...) {
        PQputCopyEnd(banco.get(), "Falha durante extração");
        while (auto* resto = PQgetResult(banco.get())) PQclear(resto);
        throw;
    }
    if (PQputCopyEnd(banco.get(), nullptr) != 1) throw runtime_error("Não foi possível terminar COPY");
    Resultado fim(PQgetResult(banco.get()), PQclear);
    while (auto* resto = PQgetResult(banco.get())) PQclear(resto);
    conferir(fim.get());
}

// tenta fazer a operacao e se der errado eu dou rollback, se der certo eu faco commit e executo tudo certo fechou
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

// abro a conexão usando PG_DSN e verifica se a tabela universidade.usuario já existe. Se existir, 
// retorna a mensagem de que o esquema já está instalado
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

map<Texto, Texto> obterParametrosPostgres(const Texto& dsn) {
    char* erro = nullptr;
    const unique_ptr<PQconninfoOption, decltype(&PQconninfoFree)> opcoes(
        PQconninfoParse(dsn.c_str(), &erro), PQconninfoFree);
    unique_ptr<char, decltype(&PQfreemem)> msg(erro, PQfreemem);
    if (!opcoes) throw runtime_error("String de conexão PostgreSQL inválida");
    map<Texto, Texto> parametros;
    for (auto* p = opcoes.get(); p->keyword; ++p)
        if (p->val) parametros.emplace(p->keyword, p->val);
    return parametros;
}

} // namespace uni
