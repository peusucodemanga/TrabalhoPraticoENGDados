SELECT setval('universidade.seq_turma', COALESCE(max(id_turma), 1), count(*) > 0)
FROM universidade.turma;

SELECT setval(pg_get_serial_sequence('universidade.curso', 'idcurso'),
              COALESCE(max(idcurso), 1), count(*) > 0)
FROM universidade.curso;

SELECT setval(pg_get_serial_sequence('universidade.vinculo', 'idvinculo'),
              COALESCE(max(idvinculo), 1), count(*) > 0)
FROM universidade.vinculo;
