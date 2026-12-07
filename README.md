# Universidade em C++

Trabalho prático de Engenharia de Dados com os dois CRUDs, a importação inicial e a extração das fontes em **C++20**. O projeto usa o dump oficial da disciplina, o esquema estrela em PostgreSQL e o workflow do Apache Hop.

| Parte | Entrega |
|---|---|
| PostgreSQL | CRUD de usuario, professor, turma e leciona e instalação das 16 tabelas do dump |
| MongoDB | Mapeamento das 16 coleções, importação e CRUD de usuario, estudante, vinculo e curso |
| Integração | Quatro dimensões e a fato turma, com PostgreSQL, MongoDB e dez CSVs públicos da UFS |

## Compilar no Windows

Use o terminal **MSYS2 UCRT64**. Instale o compilador, o CMake, o Ninja e as bibliotecas do projeto.

~~~sh
pacman -S --needed mingw-w64-ucrt-x86_64-gcc \
  mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja mingw-w64-ucrt-x86_64-pkgconf \
  mingw-w64-ucrt-x86_64-postgresql mingw-w64-ucrt-x86_64-mongo-c-driver \
  mingw-w64-ucrt-x86_64-nlohmann-json mingw-w64-ucrt-x86_64-curl \
  mingw-w64-ucrt-x86_64-icu mingw-w64-ucrt-x86_64-openssl
~~~

Na raiz do projeto, compile e confira o executável.

~~~sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/universidade.exe --ajuda
~~~

Se o PostgreSQL de desenvolvimento estiver em uma pasta versionada, indique sua raiz na configuração do CMake com `-DPostgreSQL_ROOT=C:/msys64/ucrt64/opt/pg-16`, ajustando o caminho à versão instalada. Para rodar o executável pelo PowerShell, mantenha `C:\msys64\ucrt64\bin` e, se for o caso, a pasta `bin` da instalação versionada do PostgreSQL no PATH da sessão.

O executável usa libpq, o driver MongoDB C 2.x e libbson, nlohmann/json, libcurl, ICU e OpenSSL. O Apache Hop é iniciado como um processo separado.

## Configurar o ambiente

Use PostgreSQL, MongoDB em réplica e Apache Hop 2.20 com Java 21. Para o ambiente local, copie `.env.exemplo` para `.env` e suba os bancos com `docker compose up -d --wait`. Também é possível apontar o `.env` para bancos já existentes. Para executar na AWS, siga a [configuração do RDS e do Atlas](docs/aws.md).

Configure `HOP_HOME` para a pasta que contém `hop-run.bat` ou `hop-run.sh`. Se o Java 21 estiver em uma instalação separada, ajuste `HOP_JAVA_HOME`. Execute a aplicação sempre a partir da raiz do projeto, onde ficam `dados/`, `sql/` e `hop/`.

Em PowerShell, execute os comandos a seguir. No MSYS2, use `./build/universidade.exe` no início de cada linha.

~~~powershell
.\build\universidade.exe iniciar-pg
.\build\universidade.exe iniciar-mongo
.\build\universidade.exe iniciar-dw
.\build\universidade.exe conferir-dw
.\build\universidade.exe demonstrar
.\build\universidade.exe etl
~~~

Rode `iniciar-mongo` logo depois de `iniciar-pg` para que a primeira cópia inclua os dados do dump antes que o CRUD faça alterações. As inicializações preservam dados existentes. Os CSVs oficiais acompanham o pacote. Para atualizá-los, execute `baixar-ufs`.

## Usar o CRUD

As chaves e colunas têm os nomes do dump, em minúsculas. Passe um objeto JSON diretamente ou use `@arquivo.json`. As datas de entrada usam `AAAA-MM-DD`. Para colunas opcionais, use `null`.

~~~powershell
.\build\universidade.exe crud pg professor listar --limite 5
.\build\universidade.exe crud mongo curso listar --limite 5
.\build\universidade.exe crud pg turma inserir --dados '@exemplos/nova-turma.json'
.\build\universidade.exe crud pg turma ler --chave '@exemplos/chave-turma.json'
.\build\universidade.exe crud pg turma atualizar --chave '@exemplos/chave-turma.json' --dados '@exemplos/mudanca-turma.json'
.\build\universidade.exe crud pg turma excluir --chave '@exemplos/chave-turma.json'
~~~

O comando `demonstrar` registra 32 operações e verifica os efeitos com consultas aos bancos. Os dados reservados para a demonstração são removidos ao final. Consulte as [evidências do CRUD](docs/evidencia-crud.json).

## Mostrar os pipelines no Apache Hop

O comando `etl` extrai instantâneos do PostgreSQL e do MongoDB, lê os CSVs, executa os três pipelines no Hop e imprime as contagens no DW. Para a apresentação visual, execute `preparar-fontes`, depois `interface-hop`, abra `integracao.hwf` e use a configuração **local**.

| Pipeline | Etapa |
|---|---|
| 01-dimensoes.hpl | Prepara departamentos, disciplinas, professores e semestres |
| 02-fato.hpl | Integra turmas, docências e métricas |
| 03-publicar.hpl | Publica dimensões e fatos na mesma transação PostgreSQL |

Para somar matrículas uma vez por turma, consulte `dw.v_turma`. A `dw.fato_turma` contém a granularidade turma por docente. As [consultas de conferência](sql/05_conferencia.sql) mostram as métricas, as fontes e a auditoria de volumes.

## Arquivos de apoio

- [Relatório do trabalho](docs/Relatorio-Universidade-Cpp.pdf)
- [Modelagem e regras de integração](docs/modelagem.md)
- [Roteiro da apresentação](docs/apresentacao.md)
- [Evidências da integração](docs/evidencia-integracao.json)
- [Manifesto dos CSVs oficiais](dados/manifesto.json)

As funções próprias do projeto usam nomes em português em lower camel case, como `executarCrud`, `conferirReferencias` e `prepararFontes`. Os nomes SQL seguem o dump e os nomes dos arquivos Hop seguem o fluxo de carga.

---

## Notas do ambiente local

# Ambiente de desenvolvimento

O projeto usa C++20, PostgreSQL 17 e MongoDB 8. O `compose.yaml` inicia os bancos; `compose.dev.yaml` acrescenta um contêiner com CMake, libpq, nlohmann/json e MongoDB C Driver 2.5.10 para compilar a aplicação.

## Primeira execução

No diretório do repositório, com Docker Desktop aberto:

```powershell
Copy-Item .env.exemplo .env
docker compose -f compose.yaml -f compose.dev.yaml up -d --build
docker compose -f compose.yaml -f compose.dev.yaml exec dev cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
docker compose -f compose.yaml -f compose.dev.yaml exec dev cmake --build build --parallel
docker compose -f compose.yaml -f compose.dev.yaml exec dev ./build/universidade iniciar-pg
docker compose -f compose.yaml -f compose.dev.yaml exec dev ./build/universidade iniciar-mongo
docker compose -f compose.yaml -f compose.dev.yaml exec dev ./build/universidade demonstrar
```

O arquivo `.env` contém os endereços para execução a partir do Windows. Dentro do contêiner `dev`, o Compose define os endereços internos dos bancos. O diretório `build/` e o `.env` não são versionados.

Se a porta 5432 estiver indisponível no Windows, acrescente `PG_PORT=15432` ao `.env` e troque `localhost:5432` por `localhost:15432` em `PG_DSN`.

## Uso diário

```powershell
docker compose -f compose.yaml -f compose.dev.yaml up -d
docker compose -f compose.yaml -f compose.dev.yaml exec dev cmake --build build --parallel
docker compose -f compose.yaml -f compose.dev.yaml exec dev ./build/universidade --help
```

Para parar os serviços, execute `docker compose -f compose.yaml -f compose.dev.yaml down`. Os dados permanecem nos volumes do Docker entre reinicializações.
