# Configuração na AWS

A validação foi executada localmente. A execução avaliativa requer o RDS PostgreSQL e um MongoDB Atlas hospedado na AWS. Use o acesso autorizado da equipe para configurar os serviços.

## Amazon RDS para PostgreSQL

1. Na mesma instância PostgreSQL, crie dois databases com a conta responsável pela instalação do trabalho. Execute as instruções abaixo separadamente, fora de uma transação. Use um cliente SQL ligado ao database inicial `postgres`.

   ```sql
   CREATE DATABASE universidade;
   CREATE DATABASE universidade_dw;
   ```

2. Garanta que a máquina da apresentação alcance o endpoint RDS na porta 5432 por rede autorizada (VPC, VPN ou acesso de origem controlado). Baixe o pacote de certificados do RDS para a máquina que rodará a aplicação C++ e o Hop.
3. Preencha `PG_DSN` para o database operacional e `DW_ADMIN_DSN` para o database analítico. A conexão de instalação precisa poder criar os objetos e a função, criar a role de integração e conceder os privilégios.
4. Em `DW_ETL_PASSWORD`, defina a senha do usuário `universidade_etl`. Use a mesma senha em `DW_DSN` com a codificação de URI necessária. Rode `iniciar-dw` uma vez com a conta de instalação. A carga cotidiana usa `DW_DSN`. A role pode ler as views de transformação, escrever nas tabelas de preparação e povoar as dimensões e a fato. A conta operacional é usada no `PG_DSN`.
5. Use `sslmode=verify-full` e `sslrootcert` em cada conexão RDS. Para JDBC, o executável do projeto extrai a configuração das opções de `DW_DSN`.

[Conexões PostgreSQL com SSL no Amazon RDS](https://docs.aws.amazon.com/AmazonRDS/latest/UserGuide/PostgreSQL.Concepts.General.SSL.html)

## MongoDB Atlas

1. Crie ou selecione um cluster cujo provedor seja **AWS**, com topologia compatível com transações e leituras de snapshot. Autorize o endereço ou a rede da máquina de apresentação no Atlas.
2. Crie o usuário técnico para o database `universidade`. Para rodar `iniciar-mongo`, ele precisa criar coleções, índices e aplicar `collMod` se já houver coleções. Os papéis `readWrite` e `dbAdmin` limitados a esse database atendem à inicialização. O CRUD e a carga usam leitura/escrita nas coleções de aplicação e de controle. Para limitar os privilégios no uso cotidiano, retire `dbAdmin` após a inicialização ou use um segundo usuário com `readWrite`.
3. Configure `MONGO_URI` com a string `mongodb+srv` do Atlas e `MONGO_DB=universidade`. Rode `iniciar-pg` e, em seguida, `iniciar-mongo`.

[Regiões AWS disponíveis no MongoDB Atlas](https://www.mongodb.com/docs/atlas/reference/amazon-aws/)

## Exemplos para o .env

Substitua os valores de exemplo pelos da equipe. Use caminho absoluto para o certificado. Em uma URI, codifique caracteres reservados nas credenciais de conexão. Alternativamente, as variáveis PostgreSQL aceitam a sintaxe libpq `chave=valor`, com espaços protegidos por aspas simples internas.

```dotenv
PG_DSN="host=RDS_HOST port=5432 dbname=universidade user=USUARIO password=SENHA sslmode=verify-full sslrootcert='C:/certificados/global-bundle.pem'"
DW_ADMIN_DSN="host=RDS_HOST port=5432 dbname=universidade_dw user=ADMIN password=SENHA_ADMIN sslmode=verify-full sslrootcert='C:/certificados/global-bundle.pem'"
DW_ETL_PASSWORD='SENHA_ETL'
DW_DSN="host=RDS_HOST port=5432 dbname=universidade_dw user=universidade_etl password=SENHA_ETL sslmode=verify-full sslrootcert='C:/certificados/global-bundle.pem'"
MONGO_URI='mongodb+srv://USUARIO:SENHA@CLUSTER/'
MONGO_DB=universidade
HOP_HOME='C:/apache-hop/hop'
HOP_JAVA_HOME='C:/jdk-21'
```

Guarde o `.env` fora do repositório e compartilhe o código e os documentos em um repositório da equipe. O `.gitignore` já cobre a configuração local. O dump contém os campos de login e senha usados na amostra acadêmica. Evite reutilizar esses valores como credenciais dos serviços.
