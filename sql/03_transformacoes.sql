-- Vazios na fonte UFS tornam-se NULL quando representam ausência de informação.
CREATE OR REPLACE VIEW stg.ufs_unidade_alias AS
WITH aliases AS (
    SELECT a.alias, u.dados->>'id_unidade' AS id_unidade
    FROM stg.ufs u
    CROSS JOIN LATERAL jsonb_array_elements_text(u.dados->'aliases') a(alias)
    WHERE u.arquivo = 'unidades'
)
SELECT alias, min(id_unidade) AS id_unidade
FROM aliases
GROUP BY alias
HAVING count(DISTINCT id_unidade) = 1;

CREATE OR REPLACE VIEW stg.v_departamento AS
WITH faltantes AS (
    SELECT dados->>'depto_norm' AS alias, dados->>'departamento' AS nome, true AS codigo
    FROM stg.ufs WHERE arquivo = 'componentes' AND dados->>'nivel' = 'G'
    UNION ALL
    SELECT dados->>'depto_norm', dados->>'lotacao', false
    FROM stg.ufs WHERE arquivo = 'docentes'
)
SELECT 'Universidade'::text AS origem, dados->>'cod_depto' AS referencia,
       dados->>'cod_depto' AS codigo, dados->>'nome' AS nome
FROM stg.universidade WHERE origem = 'PostgreSQL' AND tabela = 'departamento'
UNION ALL
SELECT 'UFS', 'ID:' || (dados->>'id_unidade'),
       coalesce(nullif(dados->>'sigla', ''), nullif(dados->>'sigla_academica', ''), dados->>'id_unidade'),
       dados->>'nome'
FROM stg.ufs WHERE arquivo = 'unidades'
UNION ALL
SELECT 'UFS', 'ALIAS:' || f.alias, min(f.nome) FILTER (WHERE f.codigo),
       coalesce(min(f.nome) FILTER (WHERE NOT f.codigo), min(f.nome))
FROM faltantes f LEFT JOIN stg.ufs_unidade_alias a USING (alias)
WHERE a.alias IS NULL AND f.alias <> ''
GROUP BY f.alias
UNION ALL
SELECT o.origem, '?', NULL, NULL
FROM (VALUES ('Universidade'), ('UFS')) o(origem);

CREATE OR REPLACE VIEW stg.v_disciplina AS
SELECT 'Universidade'::text AS origem, dados->>'cod_disc' AS referencia,
       dados->>'cod_disc' AS codigo, dados->>'nome' AS nome,
       (dados->>'creditos')::integer AS cr_total,
       coalesce(dados->>'depto_responsavel', '?') AS departamento_ref
FROM stg.universidade WHERE origem = 'PostgreSQL' AND tabela = 'disciplina'
UNION ALL
SELECT 'UFS', c.dados->>'codigo', c.dados->>'codigo', c.dados->>'nome',
       nullif(c.dados->>'cr_total', '')::integer,
       coalesce('ID:' || a.id_unidade, 'ALIAS:' || nullif(c.dados->>'depto_norm', ''), '?')
FROM stg.ufs c
LEFT JOIN stg.ufs_unidade_alias a ON a.alias = c.dados->>'depto_norm'
WHERE c.arquivo = 'componentes' AND c.dados->>'nivel' = 'G';

CREATE OR REPLACE VIEW stg.ufs_docencia AS
SELECT t.dados->>'turma_ref' AS turma_ref, p.key AS professor_ref, p.value AS nome
FROM stg.ufs t
JOIN stg.ufs c ON c.arquivo = 'componentes' AND c.dados->>'nivel' = 'G'
              AND c.dados->>'codigo' = t.dados->>'codigo_componente'
CROSS JOIN LATERAL jsonb_each_text(t.dados->'professores') p
WHERE t.arquivo LIKE 'turmas-%';

CREATE INDEX IF NOT EXISTS ix_ufs_componentes_codigo ON stg.ufs ((dados->>'codigo'))
    WHERE arquivo = 'componentes' AND dados->>'nivel' = 'G';

CREATE OR REPLACE VIEW stg.v_professor AS
WITH cadastro AS (
    SELECT dados->>'nome_norm' AS referencia, count(*) AS quantidade,
           min(dados->>'nome') AS nome, min(nullif(dados->>'tipo_jornada_trabalho', '')) AS jornada,
           min(nullif(dados->>'formacao', '')) AS formacao, min(dados->>'depto_norm') AS lotacao
    FROM stg.ufs WHERE arquivo = 'docentes'
    GROUP BY dados->>'nome_norm'
), ufs_professores AS (
    SELECT referencia, nome FROM cadastro WHERE referencia <> ''
    UNION
    SELECT professor_ref, nome FROM stg.ufs_docencia
)
SELECT 'UFS'::text AS origem, p.referencia, coalesce(c.nome, min(p.nome)) AS nome,
       CASE WHEN c.quantidade = 1 THEN c.jornada END AS jornada,
       CASE WHEN c.quantidade = 1 THEN c.formacao END AS formacao,
       CASE WHEN c.quantidade = 1
            THEN coalesce('ID:' || a.id_unidade, 'ALIAS:' || nullif(c.lotacao, ''), '?')
            ELSE '?' END AS lotacao_ref
FROM ufs_professores p
LEFT JOIN cadastro c USING (referencia)
LEFT JOIN stg.ufs_unidade_alias a ON a.alias = c.lotacao
GROUP BY p.referencia, c.nome, c.quantidade, c.jornada, c.formacao, c.lotacao, a.id_unidade
UNION ALL
SELECT 'Universidade', p.dados->>'mat_professor', coalesce(u.dados->>'nome', m.dados->>'nome'),
       p.dados->>'tipo_jornada_trabalho', p.dados->>'formacao',
       coalesce(p.dados->>'departamento', '?')
FROM stg.universidade p
LEFT JOIN stg.universidade u ON u.origem = 'PostgreSQL' AND u.tabela = 'usuario'
     AND u.chave = jsonb_build_object('cpf', p.dados->'cpf')
LEFT JOIN stg.universidade m ON m.origem = 'MongoDB' AND m.tabela = 'usuario'
     AND m.dados->>'cpf' = p.dados->>'cpf'
WHERE p.origem = 'PostgreSQL' AND p.tabela = 'professor'
UNION ALL
SELECT o.origem, '?', 'Docente não identificado', NULL, NULL, '?'
FROM (VALUES ('Universidade'), ('UFS')) o(origem);

CREATE OR REPLACE VIEW stg.v_semestre AS
WITH conhecidos AS (
    SELECT (dados->>'ano')::int AS ano, (dados->>'semestre')::int AS periodo
    FROM stg.universidade WHERE origem = 'PostgreSQL' AND tabela IN ('semestre', 'turma')
    UNION
    SELECT (dados->>'ano')::int, nullif(dados->>'periodo', '')::int
    FROM stg.ufs WHERE arquivo LIKE 'turmas-%'
    UNION
    SELECT NULL::int, NULL::int
)
SELECT coalesce(ano::text, '?') || ':' || coalesce(periodo::text, '?') AS referencia,
       ano, periodo
FROM conhecidos;

CREATE OR REPLACE VIEW stg.v_fato AS
WITH cursos_discentes AS (
    SELECT v.dados->>'mat_estudante' AS estudante,
           bool_or(c.dados->>'nivel' = 'Graduação') AS graduacao
    FROM stg.universidade v
    JOIN stg.universidade c ON c.origem = 'MongoDB' AND c.tabela = 'curso'
         AND c.dados->>'idcurso' = v.dados->>'curso'
    JOIN stg.universidade e ON e.origem = 'MongoDB' AND e.tabela = 'estudante'
         AND e.dados->>'mat_estudante' = v.dados->>'mat_estudante'
    WHERE v.origem = 'MongoDB' AND v.tabela = 'vinculo'
    GROUP BY v.dados->>'mat_estudante'
), inscricoes AS (
    SELECT DISTINCT ON (a.dados->>'id_turma', a.dados->>'mat_estudante')
           a.dados->>'id_turma' AS turma_ref, a.dados->>'mat_estudante' AS estudante,
           (a.dados->>'nota')::numeric AS nota
    FROM stg.universidade a
    JOIN stg.universidade e ON e.origem = 'MongoDB' AND e.tabela = 'estudante'
         AND e.dados->>'mat_estudante' = a.dados->>'mat_estudante'
    WHERE a.tabela = 'cursa'
    ORDER BY a.dados->>'id_turma', a.dados->>'mat_estudante', (a.origem = 'PostgreSQL') DESC
), metricas AS (
    SELECT i.turma_ref, count(*)::int AS matriculados,
           round(avg(i.nota), 4) AS media_notas,
           CASE WHEN count(i.nota) > 0 THEN count(*) FILTER (WHERE i.nota >= 5)::int END AS aprovados,
           CASE WHEN count(i.nota) > 0 THEN count(*) FILTER (WHERE i.nota < 5)::int END AS reprovados,
           bool_and(c.graduacao IS FALSE) AS somente_outros_niveis
    FROM inscricoes i LEFT JOIN cursos_discentes c USING (estudante)
    GROUP BY i.turma_ref
), fatos AS (
    SELECT 'Universidade'::text AS origem, t.dados->>'id_turma' AS turma_ref,
           t.dados->>'numero' AS codigo_turma, coalesce(l.dados->>'mat_professor', '?') AS professor_ref,
           d.referencia AS disciplina_ref, d.departamento_ref,
           coalesce(t.dados->>'ano', '?') || ':' || coalesce(t.dados->>'semestre', '?') AS semestre_ref,
           NULL::text AS campus, NULL::text AS situacao,
           coalesce(m.matriculados, 0) AS matriculados, m.media_notas, m.aprovados, m.reprovados
    FROM stg.universidade t
    JOIN stg.c_disciplina d ON d.origem = 'Universidade' AND d.referencia = t.dados->>'cod_disc'
    LEFT JOIN stg.universidade l ON l.origem = 'PostgreSQL' AND l.tabela = 'leciona'
         AND l.dados->>'id_turma' = t.dados->>'id_turma'
    LEFT JOIN metricas m ON m.turma_ref = t.dados->>'id_turma'
    WHERE t.origem = 'PostgreSQL' AND t.tabela = 'turma' AND NOT coalesce(m.somente_outros_niveis, false)
    UNION ALL
    SELECT 'UFS', t.dados->>'turma_ref', t.dados->>'codigo_turma', coalesce(p.key, '?'),
           d.referencia, d.departamento_ref,
           (t.dados->>'ano') || ':' || coalesce(nullif(t.dados->>'periodo', ''), '?'),
           nullif(t.dados->>'campus_turma', ''), nullif(t.dados->>'situacao_turma', ''),
           nullif(t.dados->>'matriculados', '')::int, NULL, NULL, NULL
    FROM stg.ufs t
    JOIN stg.c_disciplina d ON d.origem = 'UFS' AND d.referencia = t.dados->>'codigo_componente'
    LEFT JOIN LATERAL jsonb_object_keys(t.dados->'professores') AS p(key) ON true
    WHERE t.arquivo LIKE 'turmas-%'
)
SELECT origem, turma_ref, codigo_turma, professor_ref, disciplina_ref, departamento_ref,
       semestre_ref, row_number() OVER (PARTITION BY origem, turma_ref ORDER BY professor_ref)::int AS ordem_docente,
       campus, situacao, matriculados, media_notas, aprovados, reprovados
FROM fatos;

CREATE OR REPLACE FUNCTION dw.publicar() RETURNS bigint
LANGUAGE plpgsql
SET search_path = pg_catalog
AS $$
DECLARE
    total bigint;
BEGIN
    IF (SELECT count(*) FROM stg.contagem WHERE origem = 'UFS' AND linhas > 0) <> 10 THEN
        RAISE EXCEPTION 'Execute a extração das fontes antes de publicar';
    END IF;
    IF NOT EXISTS (SELECT 1 FROM stg.c_departamento) OR NOT EXISTS (SELECT 1 FROM stg.c_disciplina)
       OR NOT EXISTS (SELECT 1 FROM stg.c_professor) OR NOT EXISTS (SELECT 1 FROM stg.c_semestre)
       OR NOT EXISTS (SELECT 1 FROM stg.c_fato) THEN
        RAISE EXCEPTION 'Execute os pipelines de dimensões e fatos antes de publicar';
    END IF;

    INSERT INTO dw.dim_departamento (origem, referencia, codigo, nome)
    SELECT origem, referencia, codigo, nome FROM stg.c_departamento
    ON CONFLICT (origem, referencia) DO UPDATE SET codigo = excluded.codigo, nome = excluded.nome;

    INSERT INTO dw.dim_disciplina (origem, referencia, codigo, nome, cr_total, departamento_codigo, departamento_nome)
    SELECT d.origem, d.referencia, d.codigo, d.nome, d.cr_total, u.codigo, u.nome
    FROM stg.c_disciplina d JOIN stg.c_departamento u ON (u.origem, u.referencia) = (d.origem, d.departamento_ref)
    ON CONFLICT (origem, referencia) DO UPDATE SET
        codigo = excluded.codigo, nome = excluded.nome, cr_total = excluded.cr_total,
        departamento_codigo = excluded.departamento_codigo, departamento_nome = excluded.departamento_nome;

    INSERT INTO dw.dim_professor (origem, referencia, nome, jornada, formacao, lotacao_codigo, lotacao_nome)
    SELECT p.origem, p.referencia, p.nome, p.jornada, p.formacao, u.codigo, u.nome
    FROM stg.c_professor p JOIN stg.c_departamento u ON (u.origem, u.referencia) = (p.origem, p.lotacao_ref)
    ON CONFLICT (origem, referencia) DO UPDATE SET
        nome = excluded.nome, jornada = excluded.jornada, formacao = excluded.formacao,
        lotacao_codigo = excluded.lotacao_codigo, lotacao_nome = excluded.lotacao_nome;

    INSERT INTO dw.dim_semestre (referencia, ano, periodo)
    SELECT referencia, ano, periodo FROM stg.c_semestre
    ON CONFLICT (referencia) DO UPDATE SET ano = excluded.ano, periodo = excluded.periodo;

    DELETE FROM dw.fato_turma;

    INSERT INTO dw.fato_turma
        (origem, turma_ref, codigo_turma, professor_id, disciplina_id, departamento_id, semestre_id,
         ordem_docente, campus, situacao, matriculados, media_notas, aprovados, reprovados)
    SELECT f.origem, f.turma_ref, f.codigo_turma, p.professor_id, d.disciplina_id, u.departamento_id,
           s.semestre_id, f.ordem_docente, f.campus, f.situacao, f.matriculados,
           f.media_notas, f.aprovados, f.reprovados
    FROM stg.c_fato f
    JOIN dw.dim_professor p ON (p.origem, p.referencia) = (f.origem, f.professor_ref)
    JOIN dw.dim_disciplina d ON (d.origem, d.referencia) = (f.origem, f.disciplina_ref)
    JOIN dw.dim_departamento u ON (u.origem, u.referencia) = (f.origem, f.departamento_ref)
    JOIN dw.dim_semestre s ON s.referencia = f.semestre_ref;
    GET DIAGNOSTICS total = ROW_COUNT;

    IF total <> (SELECT count(*) FROM stg.c_fato) THEN
        RAISE EXCEPTION 'Há fatos sem correspondência nas dimensões';
    END IF;

    DELETE FROM dw.dim_disciplina d WHERE NOT EXISTS (
        SELECT 1 FROM stg.c_disciplina s WHERE (s.origem, s.referencia) = (d.origem, d.referencia));
    DELETE FROM dw.dim_professor d WHERE NOT EXISTS (
        SELECT 1 FROM stg.c_professor s WHERE (s.origem, s.referencia) = (d.origem, d.referencia));
    DELETE FROM dw.dim_departamento d WHERE NOT EXISTS (
        SELECT 1 FROM stg.c_departamento s WHERE (s.origem, s.referencia) = (d.origem, d.referencia));
    DELETE FROM dw.dim_semestre d WHERE NOT EXISTS (
        SELECT 1 FROM stg.c_semestre s WHERE s.referencia = d.referencia);
    RETURN total;
END;
$$;
