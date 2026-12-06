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
