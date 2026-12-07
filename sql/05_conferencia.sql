-- Consultas pra conferir o DW depois da carga (a gente roda no DBeaver)

-- Totalização no grão turma, mesmo quando há mais de um docente.
-- Usa a v_turma pra contar cada turma uma vez só, e agrupa por origem e semestre
-- turmas_com_notas: a UFS não publica notas, então lá fica 0
SELECT f.origem, s.ano, s.periodo, count(*) AS turmas,
       sum(f.matriculados) AS matriculas, count(f.media_notas) AS turmas_com_notas
FROM dw.v_turma f
JOIN dw.dim_semestre s USING (semestre_id)
GROUP BY f.origem, s.ano, s.periodo
ORDER BY f.origem, s.ano, s.periodo;

-- Amostras analíticas do esquema dimensional.
-- Junta a fato com as 4 dimensões, pra mostrar a turma 3 e a turma de teste do CRUD (98003)
SELECT f.origem, f.turma_ref, f.codigo_turma, d.codigo AS componente, d.nome AS disciplina,
       u.nome AS departamento, s.ano, s.periodo, p.nome AS professor,
       f.matriculados, f.media_notas, f.aprovados, f.reprovados
FROM dw.fato_turma f
JOIN dw.dim_semestre s USING (semestre_id)
JOIN dw.dim_professor p USING (professor_id)
JOIN dw.dim_disciplina d USING (disciplina_id)
JOIN dw.dim_departamento u USING (departamento_id)
WHERE f.origem = 'Universidade' AND f.turma_ref IN ('3', '98003')
ORDER BY f.turma_ref, f.ordem_docente;

-- Auditoria dos volumes extraídos, incluindo conjuntos vazios.
-- Quantas linhas vieram de cada fonte na extração (preparar-fontes)
SELECT origem, conjunto, linhas FROM stg.contagem ORDER BY origem, conjunto;
