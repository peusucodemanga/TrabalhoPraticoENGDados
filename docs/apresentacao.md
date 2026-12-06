# Roteiro da apresentação

Execute os comandos na raiz do projeto. No PowerShell, pode usar também `.\build\universidade.exe`.

1. Abra o projeto e mostre o dump e as quatro tabelas expostas no CRUD relacional. Observe a FK de turma para semestre e a chave composta de leciona.
2. Rode `./build/universidade.exe demonstrar`. Em cada tabela, compare os campos `antes` e `depois` de inserção, atualização e exclusão. O evento de leitura mostra o registro consultado e o resultado de uma segunda leitura. A atualização de `leciona` troca o professor e a leitura da chave antiga retorna `null`.
3. No MongoDB, mostre uma consulta por chave, o validador de um enum e os índices. Compare `db.curso.getIndexes()` com a restrição única composta do dump. Mostre as 16 coleções de dados, incluindo as três inicialmente vazias.
4. Comece o teste do ETL em um DW instalado e vazio. Rode `./build/universidade.exe conferir-dw` para mostrar as contagens iniciais. Para mostrar uma alteração integrada do CRUD, insira uma turma em `COMP0311` no semestre 2019.1 (exemplo abaixo).
5. Rode `./build/universidade.exe preparar-fontes` para registrar as contagens vindas dos três sistemas. Abra o projeto com `./build/universidade.exe interface-hop` e execute `integracao.hwf`. A alternativa em um só comando é `./build/universidade.exe etl`.
6. Execute `./build/universidade.exe conferir-dw` e as consultas em `sql/05_conferencia.sql`. Compare a turma 3 do dump (cinco matrículas, quatro notas, média 5,4250, dois aprovados e dois reprovados) com uma turma pública UFS, que tem matrículas mas não notas. Procure a turma criada no CRUD pela chave escolhida.
7. Ao reexecutar o workflow com as mesmas fontes, o resultado permanece igual. Para uma execução a partir de tabelas vazias, use um database analítico recém-instalado ou um database de demonstração dedicado.

## CRUD para demonstrar durante a carga

Execute as quatro operações com os arquivos já incluídos em `exemplos/`. Deixe a turma no banco até terminar a carga.

```text
./build/universidade.exe crud pg turma inserir --dados '@exemplos/nova-turma.json'
./build/universidade.exe crud pg turma ler --chave '@exemplos/chave-turma.json'
./build/universidade.exe crud pg turma atualizar --chave '@exemplos/chave-turma.json' --dados '@exemplos/mudanca-turma.json'
./build/universidade.exe crud pg leciona inserir --dados '@exemplos/nova-docencia.json'
./build/universidade.exe etl
```

O resultado esperado é uma turma da origem Universidade, número 98004, com o docente P100 e zero matrículas. Para limpar o exemplo, execute depois `./build/universidade.exe crud pg turma excluir --chave '@exemplos/chave-turma.json'` e refaça o ETL. A exclusão em cascata remove a docência.
