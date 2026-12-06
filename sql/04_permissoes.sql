REVOKE ALL ON FUNCTION dw.publicar() FROM PUBLIC;
GRANT USAGE ON SCHEMA stg, dw TO universidade_etl;
GRANT SELECT ON ALL TABLES IN SCHEMA stg, dw TO universidade_etl;
GRANT INSERT, TRUNCATE ON stg.universidade, stg.ufs, stg.contagem,
    stg.c_departamento, stg.c_disciplina, stg.c_professor, stg.c_semestre, stg.c_fato TO universidade_etl;
GRANT INSERT, UPDATE, DELETE ON dw.dim_departamento, dw.dim_disciplina,
    dw.dim_professor, dw.dim_semestre, dw.fato_turma TO universidade_etl;
GRANT USAGE, SELECT ON ALL SEQUENCES IN SCHEMA dw TO universidade_etl;
GRANT EXECUTE ON FUNCTION dw.publicar() TO universidade_etl;
