-- Vazios na fonte UFS tornam-se NULL quando representam ausência de informação.


-- Cria a view das unidades
-- Serve de "dicionário": dado um nome de departamento escrito de qualquer jeito (nome, sigla...),
-- descobre qual é o id_unidade dele no CSV de unidades
CREATE OR REPLACE VIEW stg.ufs_unidade_alias AS
WITH aliases AS (
    -- Cada unidade tem uma lista de apelidos (aliases), aqui abrimos essa lista, uma linha por apelido
    SELECT a.alias, u.dados->>'id_unidade' AS id_unidade
    FROM stg.ufs u
    CROSS JOIN LATERAL jsonb_array_elements_text(u.dados->'aliases') a(alias)
    WHERE u.arquivo = 'unidades'
)
SELECT alias, min(id_unidade) AS id_unidade
FROM aliases
GROUP BY alias
HAVING count(DISTINCT id_unidade) = 1; -- Só fica o apelido que aponta pra uma unidade só (se for ambíguo, descartamos)

-- Criar a view dos departamentos 
CREATE OR REPLACE VIEW stg.v_departamento AS
-- Departamentos que aparecem nas disciplinas e nos docentes, mas que podem não estar no CSV de unidades
WITH faltantes AS (
    SELECT dados->>'depto_norm' AS alias, dados->>'departamento' AS nome, true AS codigo
    -- Só as disciplinas de graduação
    FROM stg.ufs WHERE arquivo = 'componentes' AND dados->>'nivel' = 'G' 
    UNION ALL
    -- E a lotação dos docentes
    SELECT dados->>'depto_norm', dados->>'lotacao', false
    FROM stg.ufs WHERE arquivo = 'docentes'
)
-- 1ª parte: departamentos da Universidade (só do PostgreSQL)
SELECT 'Universidade'::text AS origem, dados->>'cod_depto' AS referencia,
       dados->>'cod_depto' AS codigo, dados->>'nome' AS nome
FROM stg.universidade WHERE origem = 'PostgreSQL' AND tabela = 'departamento'
UNION ALL
-- 2ª parte: unidades do CSV da UFS, referência "ID:" + id da unidade
SELECT 'UFS', 'ID:' || (dados->>'id_unidade'),
       -- Código: usa a sigla, se não tiver a sigla acadêmica, se não tiver o próprio id
       coalesce(nullif(dados->>'sigla', ''), nullif(dados->>'sigla_academica', ''), dados->>'id_unidade'),
       dados->>'nome'
FROM stg.ufs WHERE arquivo = 'unidades'
UNION ALL
-- 3ª parte: departamentos que só existem pelo nome (não achamos no CSV de unidades), referência "ALIAS:" + nome
SELECT 'UFS', 'ALIAS:' || f.alias, min(f.nome) FILTER (WHERE f.codigo),
       coalesce(min(f.nome) FILTER (WHERE NOT f.codigo), min(f.nome))
FROM faltantes f LEFT JOIN stg.ufs_unidade_alias a USING (alias)
WHERE a.alias IS NULL AND f.alias <> '' -- Não achou no dicionário de unidades
GROUP BY f.alias
UNION ALL
-- 4ª parte: um departamento "?" pra cada origem, pra quando não sabemos o departamento
SELECT o.origem, '?', NULL, NULL
FROM (VALUES ('Universidade'), ('UFS')) o(origem);

-- Cria a view das disciplinas, fazendo UNION ALL com as do CSV
CREATE OR REPLACE VIEW stg.v_disciplina AS
-- Disciplinas da Universidade (PostgreSQL)
SELECT 'Universidade'::text AS origem, dados->>'cod_disc' AS referencia,
       dados->>'cod_disc' AS codigo, dados->>'nome' AS nome,
       (dados->>'creditos')::integer AS cr_total,
       coalesce(dados->>'depto_responsavel', '?') AS departamento_ref -- Sem departamento, vai pro "?"
FROM stg.universidade WHERE origem = 'PostgreSQL' AND tabela = 'disciplina'
UNION ALL
-- Disciplinas da UFS (componentes de graduação)
SELECT 'UFS', c.dados->>'codigo', c.dados->>'codigo', c.dados->>'nome',
       nullif(c.dados->>'cr_total', '')::integer,
       -- Departamento: tenta pelo dicionário de unidades (ID:), se não achar usa o nome (ALIAS:), se não tiver nada "?"
       -- (é a mesma regra da v_departamento, pra as referências baterem)
       coalesce('ID:' || a.id_unidade, 'ALIAS:' || nullif(c.dados->>'depto_norm', ''), '?')
FROM stg.ufs c
LEFT JOIN stg.ufs_unidade_alias a ON a.alias = c.dados->>'depto_norm'
WHERE c.arquivo = 'componentes' AND c.dados->>'nivel' = 'G';

-- Cria a view do ufs_docencia, partindo dos dados do csv
-- Uma linha pra cada par (turma, professor), já que uma turma da UFS pode ter vários docentes
CREATE OR REPLACE VIEW stg.ufs_docencia AS
SELECT t.dados->>'turma_ref' AS turma_ref, p.key AS professor_ref, p.value AS nome
FROM stg.ufs t
-- Só turmas de disciplinas de graduação
JOIN stg.ufs c ON c.arquivo = 'componentes' AND c.dados->>'nivel' = 'G'
              AND c.dados->>'codigo' = t.dados->>'codigo_componente'
-- Abre o objeto de professores da turma, cada professor vira uma linha (chave = nome normalizado)
CROSS JOIN LATERAL jsonb_each_text(t.dados->'professores') p
WHERE t.arquivo LIKE 'turmas-%';

-- Índice pra acelerar a busca das disciplinas pelo código (usado nos JOINs com as turmas)
CREATE INDEX IF NOT EXISTS ix_ufs_componentes_codigo ON stg.ufs ((dados->>'codigo'))
    WHERE arquivo = 'componentes' AND dados->>'nivel' = 'G';

-- Cria a view dos professores, partindo do csv
CREATE OR REPLACE VIEW stg.v_professor AS
-- Cadastro dos docentes da UFS, agrupado pelo nome normalizado (o CSV não tem matrícula)
WITH cadastro AS (
    SELECT dados->>'nome_norm' AS referencia, count(*) AS quantidade, -- Quantas pessoas têm esse mesmo nome
           min(dados->>'nome') AS nome, min(nullif(dados->>'tipo_jornada_trabalho', '')) AS jornada,
           min(nullif(dados->>'formacao', '')) AS formacao, min(dados->>'depto_norm') AS lotacao
    FROM stg.ufs WHERE arquivo = 'docentes'
    GROUP BY dados->>'nome_norm'
), ufs_professores AS (
    -- Junta quem está no cadastro com quem aparece dando aula nas turmas (pode ter professor só nas turmas)
    SELECT referencia, nome FROM cadastro WHERE referencia <> ''
    UNION
    SELECT professor_ref, nome FROM stg.ufs_docencia
)
-- Professores da UFS
SELECT 'UFS'::text AS origem, p.referencia, coalesce(c.nome, min(p.nome)) AS nome,
       -- Se tiver mais de uma pessoa com o mesmo nome, não dá pra saber qual é, então deixamos jornada,
       -- formação e lotação em branco ("?")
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
-- Professores da Universidade, o nome vem da tabela usuario (pelo cpf)
SELECT 'Universidade', p.dados->>'mat_professor', coalesce(u.dados->>'nome', m.dados->>'nome'),
       p.dados->>'tipo_jornada_trabalho', p.dados->>'formacao',
       coalesce(p.dados->>'departamento', '?')
FROM stg.universidade p
-- Procura o nome primeiro no usuario do PostgreSQL...
LEFT JOIN stg.universidade u ON u.origem = 'PostgreSQL' AND u.tabela = 'usuario'
     AND u.chave = jsonb_build_object('cpf', p.dados->'cpf')
-- ...e se não achar, no usuario do MongoDB
LEFT JOIN stg.universidade m ON m.origem = 'MongoDB' AND m.tabela = 'usuario'
     AND m.dados->>'cpf' = p.dados->>'cpf'
WHERE p.origem = 'PostgreSQL' AND p.tabela = 'professor'
UNION ALL
-- Um professor "?" pra cada origem, pra turma sem docente
SELECT o.origem, '?', 'Docente não identificado', NULL, NULL, '?'
FROM (VALUES ('Universidade'), ('UFS')) o(origem);


-- Cria a view semestre, partindo de ambos
CREATE OR REPLACE VIEW stg.v_semestre AS
-- Todos os pares (ano, período) que aparecem em algum lugar
WITH conhecidos AS (
    -- Da Universidade: tabela semestre e as próprias turmas
    SELECT (dados->>'ano')::int AS ano, (dados->>'semestre')::int AS periodo
    FROM stg.universidade WHERE origem = 'PostgreSQL' AND tabela IN ('semestre', 'turma')
    UNION -- UNION (sem ALL) já tira os repetidos
    -- Da UFS: as turmas dos CSVs
    SELECT (dados->>'ano')::int, nullif(dados->>'periodo', '')::int
    FROM stg.ufs WHERE arquivo LIKE 'turmas-%'
    UNION
    -- Semestre desconhecido, vira o "?:?"
    SELECT NULL::int, NULL::int
)
-- A referência fica no formato "ano:período", ex: "2023:1"
SELECT coalesce(ano::text, '?') || ':' || coalesce(periodo::text, '?') AS referencia,
       ano, periodo
FROM conhecidos;

-- Cria a view de fatos, que posteriormente vai virar nossa tabela de fatos
CREATE OR REPLACE VIEW stg.v_fato AS
-- Pra cada estudante, se ele tem algum curso de graduação (junta vinculo + curso + estudante, tudo do MongoDB)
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
    -- Matrículas nas turmas (tabela cursa), que existe tanto no PostgreSQL quanto no MongoDB
    -- DISTINCT ON: se o mesmo estudante aparece na mesma turma nas duas bases, fica só uma linha
    SELECT DISTINCT ON (a.dados->>'id_turma', a.dados->>'mat_estudante')
           a.dados->>'id_turma' AS turma_ref, a.dados->>'mat_estudante' AS estudante,
           (a.dados->>'nota')::numeric AS nota
    FROM stg.universidade a
    -- Só conta estudante que existe de fato
    JOIN stg.universidade e ON e.origem = 'MongoDB' AND e.tabela = 'estudante'
         AND e.dados->>'mat_estudante' = a.dados->>'mat_estudante'
    WHERE a.tabela = 'cursa'
    ORDER BY a.dados->>'id_turma', a.dados->>'mat_estudante', (a.origem = 'PostgreSQL') DESC -- Preferência pro PostgreSQL
), metricas AS (
    -- Aqui calculamos as medidas de cada turma
    SELECT i.turma_ref, count(*)::int AS matriculados,
           round(avg(i.nota), 4) AS media_notas, -- avg ignora as notas nulas
           -- Aprovados (nota >= 5) e reprovados (nota < 5), só se a turma tiver pelo menos uma nota
           CASE WHEN count(i.nota) > 0 THEN count(*) FILTER (WHERE i.nota >= 5)::int END AS aprovados,
           CASE WHEN count(i.nota) > 0 THEN count(*) FILTER (WHERE i.nota < 5)::int END AS reprovados,
           -- Turma onde todos os alunos são de outros níveis (não graduação), pra gente tirar depois
           bool_and(c.graduacao IS FALSE) AS somente_outros_niveis
    FROM inscricoes i LEFT JOIN cursos_discentes c USING (estudante)
    GROUP BY i.turma_ref
), fatos AS (
    -- Fatos da Universidade
    SELECT 'Universidade'::text AS origem, t.dados->>'id_turma' AS turma_ref,
           t.dados->>'numero' AS codigo_turma, coalesce(l.dados->>'mat_professor', '?') AS professor_ref,
           d.referencia AS disciplina_ref, d.departamento_ref,
           coalesce(t.dados->>'ano', '?') || ':' || coalesce(t.dados->>'semestre', '?') AS semestre_ref,
           NULL::text AS campus, NULL::text AS situacao,
           coalesce(m.matriculados, 0) AS matriculados, m.media_notas, m.aprovados, m.reprovados -- Turma sem matrícula fica com 0
    FROM stg.universidade t
    -- Busca a disciplina já pronta na c_disciplina (por isso o pipeline de dimensões roda antes), e dela o departamento
    JOIN stg.c_disciplina d ON d.origem = 'Universidade' AND d.referencia = t.dados->>'cod_disc'
    -- Quem leciona a turma (só do PostgreSQL), se tiver dois professores a turma vira duas linhas
    LEFT JOIN stg.universidade l ON l.origem = 'PostgreSQL' AND l.tabela = 'leciona'
         AND l.dados->>'id_turma' = t.dados->>'id_turma'
    LEFT JOIN metricas m ON m.turma_ref = t.dados->>'id_turma'
    WHERE t.origem = 'PostgreSQL' AND t.tabela = 'turma' AND NOT coalesce(m.somente_outros_niveis, false) -- Tira turma só com alunos de outros níveis
    UNION ALL
    -- Fatos da UFS
    SELECT 'UFS', t.dados->>'turma_ref', t.dados->>'codigo_turma', coalesce(p.key, '?'),
           d.referencia, d.departamento_ref,
           (t.dados->>'ano') || ':' || coalesce(nullif(t.dados->>'periodo', ''), '?'),
           nullif(t.dados->>'campus_turma', ''), nullif(t.dados->>'situacao_turma', ''),
           -- Matriculados vem pronto no CSV, as notas não são publicadas, então média, aprovados e reprovados ficam NULL
           nullif(t.dados->>'matriculados', '')::int, NULL, NULL, NULL
    FROM stg.ufs t
    JOIN stg.c_disciplina d ON d.origem = 'UFS' AND d.referencia = t.dados->>'codigo_componente'
    -- Uma linha pra cada professor da turma (se não tiver professor, continua com "?")
    LEFT JOIN LATERAL jsonb_object_keys(t.dados->'professores') AS p(key) ON true
    WHERE t.arquivo LIKE 'turmas-%'
)
SELECT origem, turma_ref, codigo_turma, professor_ref, disciplina_ref, departamento_ref,
       -- Numera os professores de cada turma (1, 2...), o 1 é o que a v_turma usa pra contar a turma uma vez só
       semestre_ref, row_number() OVER (PARTITION BY origem, turma_ref ORDER BY professor_ref)::int AS ordem_docente,
       campus, situacao, matriculados, media_notas, aprovados, reprovados
FROM fatos;

-- Função que publica no DW (a parte L do ETL), chamada pelo pipeline 03-publicar do Hop
-- Como é uma função, roda tudo numa transação só: se der erro em qualquer ponto, nada muda no dw
CREATE OR REPLACE FUNCTION dw.publicar() RETURNS bigint
LANGUAGE plpgsql
SET search_path = pg_catalog
AS $$
DECLARE
    total bigint;
BEGIN
    -- Confere se a extração rodou (os 10 CSVs da UFS têm que ter linhas)
    IF (SELECT count(*) FROM stg.contagem WHERE origem = 'UFS' AND linhas > 0) <> 10 THEN
        RAISE EXCEPTION 'Execute a extração das fontes antes de publicar';
    END IF;
    -- Confere se os pipelines 01 e 02 rodaram (as c_ não podem estar vazias)
    IF NOT EXISTS (SELECT 1 FROM stg.c_departamento) OR NOT EXISTS (SELECT 1 FROM stg.c_disciplina)
       OR NOT EXISTS (SELECT 1 FROM stg.c_professor) OR NOT EXISTS (SELECT 1 FROM stg.c_semestre)
       OR NOT EXISTS (SELECT 1 FROM stg.c_fato) THEN
        RAISE EXCEPTION 'Execute os pipelines de dimensões e fatos antes de publicar';
    END IF;

    -- Dimensões: insere as novas, e se já existir (mesma origem e referência) só atualiza
    -- Assim os ids das dimensões continuam os mesmos entre uma carga e outra
    INSERT INTO dw.dim_departamento (origem, referencia, codigo, nome)
    SELECT origem, referencia, codigo, nome FROM stg.c_departamento
    ON CONFLICT (origem, referencia) DO UPDATE SET codigo = excluded.codigo, nome = excluded.nome;

    -- Disciplina já guarda o código e nome do departamento (pega da c_departamento)
    INSERT INTO dw.dim_disciplina (origem, referencia, codigo, nome, cr_total, departamento_codigo, departamento_nome)
    SELECT d.origem, d.referencia, d.codigo, d.nome, d.cr_total, u.codigo, u.nome
    FROM stg.c_disciplina d JOIN stg.c_departamento u ON (u.origem, u.referencia) = (d.origem, d.departamento_ref)
    ON CONFLICT (origem, referencia) DO UPDATE SET
        codigo = excluded.codigo, nome = excluded.nome, cr_total = excluded.cr_total,
        departamento_codigo = excluded.departamento_codigo, departamento_nome = excluded.departamento_nome;

    -- Mesma coisa pro professor, com o departamento onde ele está lotado
    INSERT INTO dw.dim_professor (origem, referencia, nome, jornada, formacao, lotacao_codigo, lotacao_nome)
    SELECT p.origem, p.referencia, p.nome, p.jornada, p.formacao, u.codigo, u.nome
    FROM stg.c_professor p JOIN stg.c_departamento u ON (u.origem, u.referencia) = (p.origem, p.lotacao_ref)
    ON CONFLICT (origem, referencia) DO UPDATE SET
        nome = excluded.nome, jornada = excluded.jornada, formacao = excluded.formacao,
        lotacao_codigo = excluded.lotacao_codigo, lotacao_nome = excluded.lotacao_nome;

    INSERT INTO dw.dim_semestre (referencia, ano, periodo)
    SELECT referencia, ano, periodo FROM stg.c_semestre
    ON CONFLICT (referencia) DO UPDATE SET ano = excluded.ano, periodo = excluded.periodo;

    -- A tabela de fatos é refeita do zero a cada carga
    DELETE FROM dw.fato_turma;

    -- Preenche a fato trocando as referências em texto (da c_fato) pelos ids das dimensões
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
    GET DIAGNOSTICS total = ROW_COUNT; -- Quantas linhas entraram na fato

    -- Checagem de integridade: se entrou menos linha do que tinha na c_fato, algum JOIN não achou a dimensão
    -- Nesse caso dá erro e desfaz tudo
    IF total <> (SELECT count(*) FROM stg.c_fato) THEN
        RAISE EXCEPTION 'Há fatos sem correspondência nas dimensões';
    END IF;

    -- Limpeza: apaga das dimensões o que não veio mais nessa carga (ex: professor excluído no CRUD)
    DELETE FROM dw.dim_disciplina d WHERE NOT EXISTS (
        SELECT 1 FROM stg.c_disciplina s WHERE (s.origem, s.referencia) = (d.origem, d.referencia));
    DELETE FROM dw.dim_professor d WHERE NOT EXISTS (
        SELECT 1 FROM stg.c_professor s WHERE (s.origem, s.referencia) = (d.origem, d.referencia));
    DELETE FROM dw.dim_departamento d WHERE NOT EXISTS (
        SELECT 1 FROM stg.c_departamento s WHERE (s.origem, s.referencia) = (d.origem, d.referencia));
    DELETE FROM dw.dim_semestre d WHERE NOT EXISTS (
        SELECT 1 FROM stg.c_semestre s WHERE s.referencia = d.referencia);
    RETURN total; -- Devolve quantos fatos foram publicados
END;
$$;
