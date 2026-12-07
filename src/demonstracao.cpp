#include "demonstracao.hpp"
#include "mongo.hpp"
#include "postgres.hpp"

#include <stdexcept>

namespace uni {

using namespace std;

struct ExemploCrud {
    Texto tabela;
    Json chave;
    Json dados;
    Json mudanca;
};

static const vector<ExemploCrud> exemplosPostgres = {
    {"usuario", {{"cpf", 98000000001LL}}, {{"nome", "Docente da demonstração"}}, {{"nome", "Docente revisado"}}},
    {"professor", {{"mat_professor", "DEMO001"}},
        {{"cpf", 98000000001LL}, {"departamento", "DCOMP"}, {"formacao", "Mestrado"}, {"tipo_jornada_trabalho", "20h"}},
        {{"tipo_jornada_trabalho", "40h"}}},
    {"turma", {{"id_turma", 98001}}, {{"cod_disc", "COMP0311"}, {"numero", 98001}, {"ano", 2019}, {"semestre", 1}},
        {{"numero", 98002}}},
    {"leciona", {{"id_turma", 98001}, {"mat_professor", "DEMO001"}}, Json::object(), {{"mat_professor", "P200"}}},
};

// registros de teste reservados para demonstrar o CRUD nas coleções do MongoDB
static const vector<ExemploCrud> exemplosMongo = {
    {"usuario", {{"cpf", 98000000002LL}}, {{"nome", "Discente da demonstração"}}, {{"nome", "Discente revisado"}}},
    {"estudante", {{"mat_estudante", "DEMO002"}},
        {{"cpf", 98000000002LL}, {"mc", 7}, {"ano_ingresso", 2026}}, {{"mc", 8}}},
    {"curso", {{"idcurso", -98001}}, {{"nome", "Curso da demonstração"}, {"turno", "Noturno"}, {"nivel", "Graduação"}},
        {{"turno", "Vespertino"}}},
    {"vinculo", {{"idvinculo", -98001}}, {{"mat_estudante", "DEMO002"}, {"curso", -98001}, {"status", "Ativo"}},
        {{"status", "Formando"}}},
};

static Json obterNovaChave(const ExemploCrud& exemplo) {
    auto nova = exemplo.chave;
    for (const auto& [campo, valor] : exemplo.mudanca.items())
        if (nova.contains(campo)) nova[campo] = valor;
    return nova;
}

static Json executarExemplos(const Crud& executarCrud, const vector<ExemploCrud>& exemplos) {
    auto eventos = Json::array();
    vector<pair<Texto, Json>> criados;
    const auto ler = [&](const Texto& tabela, const Json& chave) { return executarCrud({tabela, "ler", chave}); };
    for (const auto& exemplo : exemplos) {
        if (!ler(exemplo.tabela, exemplo.chave).is_null() || !ler(exemplo.tabela, obterNovaChave(exemplo)).is_null())
            throw runtime_error("Já existe um registro reservado à demonstração em " + exemplo.tabela);
    }
    try {
        for (const auto& exemplo : exemplos) {
            const auto& [tabela, chave, dados, mudanca] = exemplo;
            const auto antes = ler(tabela, chave);
            auto entrada = chave;
            entrada.update(dados);
            executarCrud({tabela, "inserir", Json::object(), entrada});
            criados.emplace_back(tabela, chave);
            const auto inserido = ler(tabela, chave);
            if (inserido.is_null()) throw runtime_error("Inserção sem efeito em " + tabela);
            eventos.push_back({{"tabela", tabela}, {"metodo", "inserir"}, {"antes", antes}, {"depois", inserido}});
            eventos.push_back({{"tabela", tabela}, {"metodo", "ler"}, {"consulta", inserido}, {"depois", ler(tabela, chave)}});
            executarCrud({tabela, "atualizar", chave, mudanca});
            const auto nova = obterNovaChave(exemplo);
            criados.back().second = nova;
            const auto atualizado = ler(tabela, nova);
            if (atualizado.is_null()) throw runtime_error("Atualização sem efeito em " + tabela);
            for (const auto& [campo, valor] : mudanca.items())
                if (atualizado.at(campo) != valor) throw runtime_error("Campo sem alteração em " + tabela);
            auto evento = Json{{"tabela", tabela}, {"metodo", "atualizar"}, {"antes", inserido}, {"depois", atualizado}};
            if (chave != nova) evento["chave_antiga_apos_atualizacao"] = ler(tabela, chave);
            eventos.push_back(move(evento));
        }
        while (!criados.empty()) {
            const auto [tabela, chave] = criados.back();
            const auto antes = ler(tabela, chave);
            executarCrud({tabela, "excluir", chave});
            const auto depois = ler(tabela, chave);
            if (!depois.is_null()) throw runtime_error("Exclusão sem efeito em " + tabela);
            eventos.push_back({{"tabela", tabela}, {"metodo", "excluir"}, {"antes", antes}, {"depois", depois}});
            criados.pop_back();
        }
    } catch (...) {
        for (auto i = criados.rbegin(); i != criados.rend(); ++i) {
            try { executarCrud({i->first, "excluir", i->second}); } catch (...) {}
        }
        throw;
    }
    return eventos;
}

// executa a bateria de testes CRUD no PostgreSQL e no MongoDB e retorna as evidências
Json demonstrarCrud(const Config& cfg, const Modelo& modelo) {
    Postgres pg(cfg.exigir("PG_DSN"));
    Mongo mongo(cfg, modelo);
    const auto pgCrud = [&](const Operacao& op) { return pg.executarCrud(modelo, op); };
    const auto mongoCrud = [&](const Operacao& op) { return mongo.executarCrud(op); };
    return {{"PostgreSQL", executarExemplos(pgCrud, exemplosPostgres)},
            {"MongoDB", executarExemplos(mongoCrud, exemplosMongo)}};
}

} // namespace uni
