#include "integracao.hpp"
#include "postgres.hpp"

namespace uni {

Json iniciarDw(const Config& cfg) {
    Postgres pg(cfg.exigir("DW_ADMIN_DSN"));
    Transacao tx(pg);
    for (const auto* arquivo : {"02_dw.sql", "03_transformacoes.sql"})
        pg.executar(lerArquivo(cfg.raiz / "sql" / arquivo));
    if (pg.linhas("SELECT to_json(EXISTS (SELECT 1 FROM pg_roles WHERE rolname = 'universidade_etl'))").front() != true)
        pg.executar("CREATE ROLE universidade_etl LOGIN");
    pg.executar("ALTER ROLE universidade_etl PASSWORD " + pg.literal(cfg.exigir("DW_ETL_PASSWORD")));
    const auto banco = pg.linhas("SELECT to_json(current_database())").front().get<Texto>();
    pg.executar("GRANT CONNECT ON DATABASE " + pg.identificador(banco) + " TO universidade_etl");
    pg.executar(lerArquivo(cfg.raiz / "sql" / "04_permissoes.sql"));
    tx.confirmar();
    return "Esquemas stg e dw e usuário universidade_etl configurados.";
}

Json conferirDw(const Config& cfg) {
    Postgres pg(cfg.exigir("DW_DSN"));
    auto contagens = Json::object();
    for (const char* tabela : {"dim_departamento", "dim_disciplina", "dim_professor", "dim_semestre", "fato_turma"})
        contagens[tabela] = pg.linhas("SELECT to_json(count(*)) FROM dw." + pg.identificador(tabela)).front();
    const auto turmas = pg.linhas(R"sql(
        SELECT row_to_json(q) FROM (
            SELECT f.origem, s.ano, count(*) AS turmas, sum(f.matriculados) AS matriculados,
                   count(f.media_notas) AS turmas_com_notas
            FROM dw.v_turma f JOIN dw.dim_semestre s USING (semestre_id)
            GROUP BY f.origem, s.ano ORDER BY f.origem, s.ano
        ) q
    )sql");
    return {{"linhas", contagens}, {"turmas_por_fonte_e_ano", turmas}};
}

} // namespace uni
