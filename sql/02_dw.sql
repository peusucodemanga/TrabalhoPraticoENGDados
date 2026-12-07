CREATE SCHEMA IF NOT EXISTS stg;
CREATE SCHEMA IF NOT EXISTS dw;

-- Cria as tabelas relacionado as mesas de trabalho, onde vamos despejar os dados depois
-- de termos removido informações pessoas e padronizado

-- (servem só de moldes, não tem dados ainda)
CREATE TABLE IF NOT EXISTS stg.universidade (
    origem text NOT NULL, -- Guardamos a origem  (pode vir do postgres ou do mongo)
    tabela text NOT NULL, -- A tabela de origem
    chave jsonb NOT NULL,
    dados jsonb NOT NULL,
    PRIMARY KEY (origem, tabela, chave)
);

CREATE TABLE IF NOT EXISTS stg.ufs (
    arquivo text NOT NULL, -- Qual arquivo
    linha integer NOT NULL, -- Qual linha do arquivo
    dados jsonb NOT NULL,
    PRIMARY KEY (arquivo, linha)
);

CREATE TABLE IF NOT EXISTS stg.contagem (
    origem text NOT NULL,
    conjunto text NOT NULL,
    linhas integer NOT NULL,
    PRIMARY KEY (origem, conjunto)
);

-- Assinatura (SHA-256) dos CSVs da UFS que estão em stg.ufs.
-- Se os arquivos não mudaram, a extração mantém stg.ufs e não reenvia os CSVs.
CREATE TABLE IF NOT EXISTS stg.ufs_versao (
    assinatura text PRIMARY KEY,
    carregado_em timestamptz NOT NULL DEFAULT now()
);


-- Aqui começam as tabelas de carregamento, guardam o resultado 
-- pronto das views, antes da transformação do ETL

-- Preenchida pela view (v_departamento)
CREATE TABLE IF NOT EXISTS stg.c_departamento (
    origem text NOT NULL,
    referencia text NOT NULL,
    codigo text,
    nome text,
    PRIMARY KEY (origem, referencia)
);


-- Preenchida pela view (v_disciplina)
CREATE TABLE IF NOT EXISTS stg.c_disciplina (
    origem text NOT NULL,
    referencia text NOT NULL,
    codigo text NOT NULL,
    nome text NOT NULL,
    cr_total integer,
    departamento_ref text NOT NULL,
    PRIMARY KEY (origem, referencia)
);

-- Preenchida pela view (v_professor)
CREATE TABLE IF NOT EXISTS stg.c_professor (
    origem text NOT NULL,
    referencia text NOT NULL,
    nome text,
    jornada text,
    formacao text,
    lotacao_ref text NOT NULL,
    PRIMARY KEY (origem, referencia)
);

-- Preenchida pela view (v_semestre)
CREATE TABLE IF NOT EXISTS stg.c_semestre (
    referencia text PRIMARY KEY,
    ano integer,
    periodo integer
);

-- Prenchida pela view (v_fato)
CREATE TABLE IF NOT EXISTS stg.c_fato (
    origem text NOT NULL,
    turma_ref text NOT NULL,
    codigo_turma text,
    professor_ref text NOT NULL,
    disciplina_ref text NOT NULL,
    departamento_ref text NOT NULL,
    semestre_ref text NOT NULL,
    ordem_docente integer NOT NULL,
    campus text,
    situacao text,
    matriculados integer,
    media_notas numeric(15, 4),
    aprovados integer,
    reprovados integer,
    PRIMARY KEY (origem, turma_ref, professor_ref)
);


-- Nossas tabelas do dataware house de fato
-- Não gravamos diretamente nela por alguns motivos como:

-- v_fato precisa de c_disciplina pra descobrir o departamento de cada turma
-- A vitrine só muda se tudo estiver dado certo, caso contrário iamos preencher ela de dados incorretos
CREATE TABLE IF NOT EXISTS dw.dim_departamento (
    departamento_id bigint GENERATED ALWAYS AS IDENTITY PRIMARY KEY,
    origem text NOT NULL,
    referencia text NOT NULL,
    codigo text,
    nome text,
    UNIQUE (origem, referencia)
);

CREATE TABLE IF NOT EXISTS dw.dim_disciplina (
    disciplina_id bigint GENERATED ALWAYS AS IDENTITY PRIMARY KEY,
    origem text NOT NULL,
    referencia text NOT NULL,
    codigo text NOT NULL,
    nome text NOT NULL,
    cr_total integer,
    departamento_codigo text,
    departamento_nome text,
    UNIQUE (origem, referencia)
);

CREATE TABLE IF NOT EXISTS dw.dim_professor (
    professor_id bigint GENERATED ALWAYS AS IDENTITY PRIMARY KEY,
    origem text NOT NULL,
    referencia text NOT NULL,
    nome text,
    jornada text,
    formacao text,
    lotacao_codigo text,
    lotacao_nome text,
    UNIQUE (origem, referencia)
);

CREATE TABLE IF NOT EXISTS dw.dim_semestre (
    semestre_id bigint GENERATED ALWAYS AS IDENTITY PRIMARY KEY,
    referencia text NOT NULL UNIQUE,
    ano integer,
    periodo integer
);

CREATE TABLE IF NOT EXISTS dw.fato_turma (
    origem text NOT NULL,
    turma_ref text NOT NULL,
    codigo_turma text,
    professor_id bigint NOT NULL REFERENCES dw.dim_professor,
    disciplina_id bigint NOT NULL REFERENCES dw.dim_disciplina,
    departamento_id bigint NOT NULL REFERENCES dw.dim_departamento,
    semestre_id bigint NOT NULL REFERENCES dw.dim_semestre,
    ordem_docente integer NOT NULL CHECK (ordem_docente > 0),
    campus text,
    situacao text,
    matriculados integer CHECK (matriculados >= 0), -- Temos algumas regras de integridade
    media_notas numeric(15, 4),
    aprovados integer CHECK (aprovados >= 0),
    reprovados integer CHECK (reprovados >= 0),
    PRIMARY KEY (origem, turma_ref, professor_id),
    UNIQUE (origem, turma_ref, ordem_docente),
    CHECK ((media_notas IS NULL AND aprovados IS NULL AND reprovados IS NULL)
        OR (media_notas IS NOT NULL AND aprovados IS NOT NULL AND reprovados IS NOT NULL
            AND aprovados + reprovados BETWEEN 1 AND matriculados))
);

CREATE INDEX IF NOT EXISTS ix_fato_semestre ON dw.fato_turma (semestre_id);
CREATE INDEX IF NOT EXISTS ix_fato_disciplina ON dw.fato_turma (disciplina_id);
CREATE INDEX IF NOT EXISTS ix_fato_docente ON dw.fato_turma (professor_id);

-- View pro caso de querermos responder perguntas sobre turmas, uma vez que
-- na fato_turma, a granularidade é de uma linha pra cada turma e professor, podendo
-- repetir os professor

-- Aqui só pegamos o primeiro professor (ordem docente = 1)
CREATE OR REPLACE VIEW dw.v_turma AS
SELECT * FROM dw.fato_turma WHERE ordem_docente = 1;
