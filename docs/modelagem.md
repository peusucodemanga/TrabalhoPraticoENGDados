# Modelagem e regras de integração

## Pesquisa NoSQL

| Família | Representação | Exemplo |
|---|---|---|
| Chave-valor | A aplicação endereça valores e estruturas de dados por uma chave | Redis |
| Colunas largas | A chave de partição distribui os dados e as colunas de clustering organizam a consulta na partição | Apache Cassandra |
| Grafo de propriedades | Nós e relações têm propriedades e permitem explorar caminhos | Neo4j |
| Documentos | Documentos BSON admitem objetos aninhados, vetores e índices sobre campos | MongoDB |

O enunciado determina MongoDB. Nesse modelo, incorporar e-mails e telefones no documento de usuário mantém atributos multivalorados juntos. Referenciar docentes, estudantes, cursos, turmas e disciplinas mantém entidades compartilhadas independentes e permite impor chaves próprias nas relações associativas. O mapeamento parte do esquema lógico do dump, incluindo tabelas inicialmente vazias.

[Tipos de dados do Redis](https://redis.io/docs/latest/develop/data-types/) · [Modelagem no Cassandra](https://cassandra.apache.org/doc/latest/cassandra/developing/data-modeling/intro.html) · [Conceitos do Neo4j](https://neo4j.com/docs/getting-started/appendix/graphdb-concepts/) · [Modelagem no MongoDB](https://www.mongodb.com/docs/manual/data-modeling/best-practices/)

## Mapeamento integral do dump

As coleções têm o mesmo nome da tabela. Os nomes de coluna ficam em minúsculas, conforme a normalização do PostgreSQL para identificadores sem aspas. A tabela abaixo registra as relações presentes no SQL. O arquivo `dados/modelo.json` enumera todos os campos e seus domínios.

| Coleção | Chave primária lógica | Referências e outras restrições |
|---|---|---|
| usuario | cpf | login único quando preenchido. Email e telefone são arrays |
| professor | mat_professor | cpf para usuario e único, departamento para departamento |
| departamento | cod_depto | chefe para professor. Orçamento preenchido precisa ser positivo |
| curso | idcurso | combinação única de nome, turno, campus e nível quando preenchida |
| estudante | mat_estudante | cpf para usuario e único. MC tem precisão 2 e escala 0 |
| vinculo | idvinculo | mat_estudante para estudante, curso para curso |
| projeto | id_projeto | Descrição opcional |
| plano | mat_estudante, ano | referências a estudante, projeto e professor |
| disciplina | cod_disc | pre_req para disciplina e depto_responsavel para departamento. Créditos de 1 a 11 |
| semestre | ano, semestre | datas opcionais, inclusive o nome original data_fom |
| sala | id_sala | Descrição opcional |
| horario | id_horario | Dia e slot obrigatórios |
| turma | id_turma | cod_disc para disciplina, ano e semestre para semestre. Combinação de disciplina, número, semestre e ano única quando preenchida |
| leciona | id_turma, mat_professor | referências a turma e professor |
| alocacao | id_turma, id_horario | combinação id_horario e id_sala única quando preenchida. O dump não define FKs aqui |
| cursa | mat_estudante, id_turma | referências a estudante e turma. Nota opcional |

- **Chaves e nulos.** O MongoDB gera um `_id` técnico. Índices únicos, inclusive compostos, protegem as chaves lógicas. Índices únicos parciais preservam o comportamento das restrições únicas do PostgreSQL para combinações com NULL.
- **Domínio e obrigatoriedade.** Validadores `$jsonSchema` verificam tipos BSON, limites, enumerações e campos obrigatórios. CPF e demais números inteiros usam BSON int ou long, notas e valores reais usam double, datas usam BSON Date e os vetores VARCHAR usam arrays.
- **Integridade referencial.** A aplicação verifica cada FK vinculada ao CRUD e executa a alteração junto a suas ações referenciais na mesma transação. A referência composta segue `MATCH SIMPLE`. Alterações das chaves referenciadas propagam a nova chave. Exclusões respeitam as ações do dump. Em particular, o `SET NULL` de `plano.mat_estudante` é incompatível com sua participação na PK, então a existência desse plano impede a exclusão, como no PostgreSQL. O documento de controle serializa as mutações para evitar uma remoção concorrente à inserção de dependentes. Operações diretas por outro cliente podem contornar a checagem entre coleções.
- **Importação.** O carregador lê todas as tabelas e valida as referências após inserir, dentro de uma transação. Essa ordem resolve o ciclo inicial entre professor e departamento. As sequências do PostgreSQL e os contadores do MongoDB são inicializados acima dos IDs do dump.

[Validação de esquema](https://www.mongodb.com/docs/manual/core/schema-validation/) · [Índices parciais](https://www.mongodb.com/docs/manual/core/index-partial/) · [Transações](https://www.mongodb.com/docs/manual/core/transactions/)

## Esquema estrela

| Objeto | Grão ou atributos |
|---|---|
| dim_professor | Um docente por origem e identificador, com nome, jornada, formação e lotação |
| dim_disciplina | Um componente por origem e código, com nome, unidade responsável e cr_total |
| dim_departamento | Uma unidade por origem e identificador, com código ou sigla e nome |
| dim_semestre | Um par ano e período, compartilhado pelas fontes |
| fato_turma | Uma linha por origem, turma e docente. Inclui chaves das quatro dimensões, matriculados, média, aprovados e reprovados |

**Universidade.** O PostgreSQL é a fonte de referência para turmas, docências, disciplinas e departamentos. O MongoDB fornece o cadastro discente e a classificação por nível, pelo caminho estudante → vínculo → curso. Matrículas de `cursa` são consolidadas por turma e estudante, dando preferência à nota relacional quando a matrícula está nos dois bancos. Para o esquema acadêmico sem nível da turma, excluem-se apenas turmas cujos discentes matriculados têm todos nível conhecido e exclusivamente fora da graduação. São preservadas turmas vazias e casos sem informação suficiente de nível. Centro responsável e lotação são atributos distintos.

**UFS.** São lidos os quatro conjuntos do catálogo Ensino e os sete arquivos anuais de turmas, de 2020 a 2026. O código do componente identifica o nível `G` no cadastro curricular. A junção usa o código do componente. Unidades são resolvidas por nome, sigla ou sigla acadêmica normalizados. Quando não há correspondência única, conserva-se o valor publicado, sinalizado pela referência `ALIAS:`. Docentes são associados por nome normalizado, pois o SIAPE está mascarado no CSV e o arquivo de turmas fornece nomes. Para um nome ausente do cadastro atual, conserva-se o nome publicado na turma e deixam-se os demais atributos sem informação. Correspondências ambíguas tampouco recebem atributos de uma pessoa específica. Em turmas sem docente usa-se o membro “Docente não identificado”. Quando a UFS não publica um ID de turma, a chave usa uma impressão digital de seus campos descritivos e um ordinal para linhas com a mesma combinação. A situação publicada é preservada.

**Métricas.** No dump, `cursa` determina a contagem de discentes por turma. A média considera só as notas disponíveis. Aprovados têm nota maior ou igual a 5, reprovados têm nota inferior a 5. Quando não há notas, as três métricas ficam NULL. Na UFS, o CSV fornece `matriculados`, e as métricas de nota ficam NULL. Os valores da turma são repetidos por docente para permitir a análise de cada professor. Para totalizar turmas ou matrículas uma única vez, use `dw.v_turma`. Médias de turmas não equivalem à média ponderada de notas individuais.

[Dados UFS: Turmas](https://dados.ufs.br/dataset/turmas) · [Componentes Curriculares](https://dados.ufs.br/dataset/componentes_curriculares) · [Docentes](https://dados.ufs.br/dataset/docentes) · [Unidades Acadêmicas](https://dados.ufs.br/dataset/unidades_academicas)
