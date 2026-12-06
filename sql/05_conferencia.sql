-- Totalização no grão turma, mesmo quando há mais de um docente.
SELECT f.origem, s.ano, s.periodo, count(*) AS turmas,
       sum(f.matriculados) AS matriculas, count(f.media_notas) AS turmas_com_notas
FROM dw.v_turma f
JOIN dw.dim_semestre s USING (semestre_id)
GROUP BY f.origem, s.ano, s.periodo
ORDER BY f.origem, s.ano, s.periodo;

-- Amostras analíticas do esquema dimensional.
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
SELECT origem, conjunto, linhas FROM stg.contagem ORDER BY origem, conjunto;
