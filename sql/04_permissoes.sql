-- Permissões do usuário de integração (universidade_etl), rodado no final do iniciar-dw
-- A ideia é ele ter só o necessário pro ETL, sem ser dono de nada

-- Ninguém além de quem a gente liberar pode chamar a função de publicar
REVOKE ALL ON FUNCTION dw.publicar() FROM PUBLIC;
-- Pode enxergar os esquemas e ler todas as tabelas deles
GRANT USAGE ON SCHEMA stg, dw TO universidade_etl;
GRANT SELECT ON ALL TABLES IN SCHEMA stg, dw TO universidade_etl;
-- Na área de preparação ele só insere e esvazia (é o que a extração e os pipelines fazem)
GRANT INSERT, TRUNCATE ON stg.universidade, stg.ufs, stg.ufs_versao, stg.contagem,
    stg.c_departamento, stg.c_disciplina, stg.c_professor, stg.c_semestre, stg.c_fato TO universidade_etl;
-- No esquema estrela ele insere, atualiza e apaga (é o que a dw.publicar faz)
GRANT INSERT, UPDATE, DELETE ON dw.dim_departamento, dw.dim_disciplina,
    dw.dim_professor, dw.dim_semestre, dw.fato_turma TO universidade_etl;
-- Sequências pros ids das dimensões
GRANT USAGE, SELECT ON ALL SEQUENCES IN SCHEMA dw TO universidade_etl;
-- E por fim, libera a função de publicar pra ele
GRANT EXECUTE ON FUNCTION dw.publicar() TO universidade_etl;
