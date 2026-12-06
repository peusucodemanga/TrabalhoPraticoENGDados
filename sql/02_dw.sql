CREATE SCHEMA IF NOT EXISTS stg;
CREATE SCHEMA IF NOT EXISTS dw;

CREATE TABLE IF NOT EXISTS stg.universidade (
    origem text NOT NULL,
    tabela text NOT NULL,
    chave jsonb NOT NULL,
    dados jsonb NOT NULL,
    PRIMARY KEY (origem, tabela, chave)
);

CREATE TABLE IF NOT EXISTS stg.ufs (
    arquivo text NOT NULL,
    linha integer NOT NULL,
    dados jsonb NOT NULL,
    PRIMARY KEY (arquivo, linha)
);

CREATE TABLE IF NOT EXISTS stg.contagem (
    origem text NOT NULL,
    conjunto text NOT NULL,
    linhas integer NOT NULL,
    PRIMARY KEY (origem, conjunto)
);

CREATE TABLE IF NOT EXISTS stg.c_departamento (
    origem text NOT NULL,
    referencia text NOT NULL,
    codigo text,
    nome text,
    PRIMARY KEY (origem, referencia)
);

CREATE TABLE IF NOT EXISTS stg.c_disciplina (
    origem text NOT NULL,
    referencia text NOT NULL,
    codigo text NOT NULL,
    nome text NOT NULL,
    cr_total integer,
    departamento_ref text NOT NULL,
    PRIMARY KEY (origem, referencia)
);

CREATE TABLE IF NOT EXISTS stg.c_professor (
    origem text NOT NULL,
    referencia text NOT NULL,
    nome text,
    jornada text,
    formacao text,
    lotacao_ref text NOT NULL,
    PRIMARY KEY (origem, referencia)
);

CREATE TABLE IF NOT EXISTS stg.c_semestre (
    referencia text PRIMARY KEY,
    ano integer,
    periodo integer
);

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
    matriculados integer CHECK (matriculados >= 0),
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

CREATE OR REPLACE VIEW dw.v_turma AS
SELECT * FROM dw.fato_turma WHERE ordem_docente = 1;
