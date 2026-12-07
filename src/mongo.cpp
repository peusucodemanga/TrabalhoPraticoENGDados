#include "mongo.hpp"
#include "postgres.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <exception>
#include <limits>
#include <stdexcept>

namespace uni {

using namespace std;

using DocumentoBson = unique_ptr<bson_t, decltype(&bson_destroy)>;
using SessaoMongo = unique_ptr<mongoc_client_session_t, decltype(&mongoc_client_session_destroy)>;

// encapsula o bson_error_t e uma cópia da resposta BSON do MongoDB permitindo propagar detalhes do erro
class FalhaMongo : public runtime_error {
public:
    FalhaMongo(const bson_error_t& falha, const bson_t* documento)
        : runtime_error(falha.message), erro(falha), resposta(documento ? bson_copy(documento) : nullptr, bson_destroy) {}
    bson_error_t erro;
    DocumentoBson resposta;
};

// da bson_init no construtor e bson_destroy no destrutor evitando vazamento de memória
class RespostaMongo {
public:
    bson_t valor;
    RespostaMongo() { bson_init(&valor); }
    ~RespostaMongo() { bson_destroy(&valor); }
};

// converte o json para string json e converte em um documento bson
static DocumentoBson codificarBson(const auto& dados) {
    bson_error_t falha{};
    const auto texto = dados.dump();
    DocumentoBson doc(bson_new_from_json(reinterpret_cast<const uint8_t*>(texto.data()), static_cast<ssize_t>(texto.size()), &falha), bson_destroy);
    if (!doc) throw FalhaMongo(falha, nullptr);
    return doc;
}

// converte um bson em extended json
static Json decodificarBson(const bson_t* doc) {
    size_t tamanho = 0;
    const unique_ptr<char, decltype(&bson_free)> texto(
        bson_as_relaxed_extended_json(doc, &tamanho), bson_free);
    if (!texto) throw runtime_error("Documento BSON inválido");
    return Json::parse(texto.get(), texto.get() + tamanho);
}

// remove campos internos ou privados e transforma datas
static Json limparRetorno(Json linha) {
    linha = omitirCamposPrivados(move(linha));
    if (linha.is_object()) {
        for (auto& valor : linha) {
            if (valor.is_object() && valor.contains("$date") && valor["$date"].is_string())
                valor = valor["$date"].get<Texto>().substr(0, 10);
        }
    }
    return linha;
}

// é o construtor faz leitura do MONGO_DB e cria o mongoc_client_t
Mongo::Mongo(const Config& cfg, const Modelo& m)
    : modelo(m), cliente(nullptr, mongoc_client_destroy), banco(cfg.obter("MONGO_DB", "universidade")) {
    const auto endereco = cfg.exigir("MONGO_URI");
    bson_error_t erro{};
    const unique_ptr<mongoc_uri_t, decltype(&mongoc_uri_destroy)> uri(
        mongoc_uri_new_with_error(endereco.c_str(), &erro), mongoc_uri_destroy);
    if (!uri) throw runtime_error("MONGO_URI inválida");
    if (!mongoc_uri_has_option(uri.get(), MONGOC_URI_SERVERSELECTIONTIMEOUTMS))
        mongoc_uri_set_option_as_int32(uri.get(), MONGOC_URI_SERVERSELECTIONTIMEOUTMS, 8000);
    cliente.reset(mongoc_client_new_from_uri_with_error(uri.get(), &erro));
    if (!cliente) throw runtime_error("O driver não conseguiu inicializar a conexão MongoDB");
}

// retorna um handle RAII para a coleção
Mongo::Colecao Mongo::abrirColecao(const Texto& nome) {
    return {mongoc_client_get_collection(cliente.get(), banco.c_str(), nome.c_str()), mongoc_collection_destroy};
}

// converte o json de opções em bson
Mongo::Documento Mongo::opcoes(const Json& configuracao) {
    auto doc = codificarBson(configuracao);
    bson_error_t erro{};
    if (sessao && !mongoc_client_session_append(sessao, doc.get(), &erro))
        throw FalhaMongo(erro, nullptr);
    return doc;
}

// retorna um set com os nomes de todas as coleções existentes no database
set<Texto> Mongo::listarColecoes() {
    const unique_ptr<mongoc_database_t, decltype(&mongoc_database_destroy)> base(
        mongoc_client_get_database(cliente.get(), banco.c_str()), mongoc_database_destroy);
    bson_error_t erro{};
    const unique_ptr<char*, decltype(&bson_strfreev)> nomes(
        mongoc_database_get_collection_names_with_opts(base.get(), nullptr, &erro), bson_strfreev);
    if (!nomes) throw FalhaMongo(erro, nullptr);
    set<Texto> resultado;
    for (auto** atual = nomes.get(); *atual; ++atual) resultado.emplace(*atual);
    return resultado;
}

// percorre o cursor decodificando cada bson para json e retorna um array json com os documentos encontrados
Json Mongo::buscar(const Texto& nome, const Json& filtro, const Json& configuracao) {
    const auto colecao = abrirColecao(nome);
    const auto selecao = codificarBson(filtro);
    const auto op = opcoes(configuracao);
    const unique_ptr<mongoc_cursor_t, decltype(&mongoc_cursor_destroy)> cursor(
        mongoc_collection_find_with_opts(colecao.get(), selecao.get(), op.get(), nullptr), mongoc_cursor_destroy);
    const bson_t* doc = nullptr;
    auto encontrados = Json::array();
    while (mongoc_cursor_next(cursor.get(), &doc)) encontrados.push_back(decodificarBson(doc));
    bson_error_t erro{};
    const bson_t* resposta = nullptr;
    if (mongoc_cursor_error_document(cursor.get(), &erro, &resposta)) throw FalhaMongo(erro, resposta);
    return encontrados;
}

// permite escritas como inserir, atualizar e excluir
void Mongo::escrever(const Texto& nome, const Texto& acao, const Json& filtro, const Json& valores, bool todas, bool criar) {
    const auto colecao = abrirColecao(nome);
    const auto selecao = codificarBson(filtro);
    const auto doc = codificarBson(valores);
    const auto op = opcoes(criar ? Json{{"upsert", true}} : Json::object());
    RespostaMongo resposta;
    bson_error_t erro{};
    bool ok;
    if (acao == "inserir") {
        ok = mongoc_collection_insert_one(colecao.get(), doc.get(), op.get(), &resposta.valor, &erro);
    } else if (acao == "excluir") {
        ok = mongoc_collection_delete_one(colecao.get(), selecao.get(), op.get(), &resposta.valor, &erro);
    } else if (todas) {
        ok = mongoc_collection_update_many(colecao.get(), selecao.get(), doc.get(), op.get(), &resposta.valor, &erro);
    } else {
        ok = mongoc_collection_update_one(colecao.get(), selecao.get(), doc.get(), op.get(), &resposta.valor, &erro);
    }
    if (!ok) throw FalhaMongo(erro, &resposta.valor);
}

// executa um comando administrativo no banco
void Mongo::executarComando(const nlohmann::ordered_json& comando) {
    const auto doc = codificarBson(comando);
    RespostaMongo resposta;
    bson_error_t erro{};
    if (!mongoc_client_command_with_opts(cliente.get(), banco.c_str(), doc.get(), nullptr, nullptr, &resposta.valor, &erro))
        throw FalhaMongo(erro, &resposta.valor);
}

// inicia uma sessão e executa acao() dentro de mongoc_client_session_with_transaction, incrementa o campo versao do documento _controle._id = "integridade" para serializar mutações concorrentes e proteger a integridade referencial
Json Mongo::executarTransacao(const function<Json()>& acao) {
    bson_error_t erro{};
    const SessaoMongo transacao(mongoc_client_start_session(cliente.get(), nullptr, &erro), mongoc_client_session_destroy);
    if (!transacao) throw FalhaMongo(erro, nullptr);
    const function<Json()> alterar = [&] {
        escrever("_controle", "atualizar", {{"_id", "integridade"}}, {{"$inc", {{"versao", 1}}}});
        return acao();
    };
    struct Contexto {
        const function<Json()>& acao;
        Json valor;
        exception_ptr falha;
    };
    Contexto contexto{alterar, nullptr, nullptr};
    sessao = transacao.get();
    const auto rotina = [](mongoc_client_session_t*, void* arg, bson_t** resposta, bson_error_t* erroCb) -> bool {
        auto& c = *static_cast<Contexto*>(arg);
        c.falha = nullptr;
        try {
            c.valor = c.acao();
            return true;
        } catch (const FalhaMongo& erroMongo) {
            c.falha = current_exception();
            *erroCb = erroMongo.erro;
            if (erroMongo.resposta) *resposta = bson_copy(erroMongo.resposta.get());
        } catch (const exception& erroLocal) {
            c.falha = current_exception();
            bson_set_error(erroCb, MONGOC_ERROR_CLIENT, 1, "%s", erroLocal.what());
        }
        return false;
    };
    const auto op = unique_ptr<mongoc_transaction_opt_t, decltype(&mongoc_transaction_opts_destroy)>(
        mongoc_transaction_opts_new(), mongoc_transaction_opts_destroy);
    const auto leitura = unique_ptr<mongoc_read_concern_t, decltype(&mongoc_read_concern_destroy)>(
        mongoc_read_concern_new(), mongoc_read_concern_destroy);
    const auto escrita = unique_ptr<mongoc_write_concern_t, decltype(&mongoc_write_concern_destroy)>(
        mongoc_write_concern_new(), mongoc_write_concern_destroy);
    mongoc_read_concern_set_level(leitura.get(), "snapshot");
    mongoc_write_concern_set_wmajority(escrita.get(), 10000);
    mongoc_transaction_opts_set_read_concern(op.get(), leitura.get());
    mongoc_transaction_opts_set_write_concern(op.get(), escrita.get());
    RespostaMongo resposta;
    const auto ok = mongoc_client_session_with_transaction(sessao, rotina, op.get(), &contexto, &resposta.valor, &erro);
    sessao = nullptr;
    if (!ok) {
        if (contexto.falha) rethrow_exception(contexto.falha);
        throw FalhaMongo(erro, &resposta.valor);
    }
    return contexto.valor;
}

// abre uma sessão de leitura e associa sessao durante a execução de acao() e garante limpeza do ponteiro mesmo em caso de exceção
void Mongo::lerInstantaneo(const function<void()>& acao) {
    const unique_ptr<mongoc_session_opt_t, decltype(&mongoc_session_opts_destroy)> op(
        mongoc_session_opts_new(), mongoc_session_opts_destroy);
    mongoc_session_opts_set_snapshot(op.get(), true);
    bson_error_t erro{};
    const SessaoMongo leitura(mongoc_client_start_session(cliente.get(), op.get(), &erro), mongoc_client_session_destroy);
    if (!leitura) throw FalhaMongo(erro, nullptr);
    sessao = leitura.get();
    try {
        acao();
    } catch (...) {
        sessao = nullptr;
        throw;
    }
    sessao = nullptr;
}

// verifica se um bsonType está na lista de tipos permitidos de um campo no modelo.json
static bool contemTipo(const Json& tipos, const char* tipo) {
    return find(tipos.begin(), tipos.end(), tipo) != tipos.end();
}

// converte um valor json para int64_t
static int64_t lerInteiro(const Json& valor) {
    if (valor.is_number_unsigned()) {
        const auto n = valor.get<uint64_t>();
        if (n <= static_cast<uint64_t>(numeric_limits<int64_t>::max()))
            return static_cast<int64_t>(n);
    } else if (valor.is_number_integer()) {
        return valor.get<int64_t>();
    } else if (valor.is_string()) {
        const auto texto = valor.get<Texto>();
        int64_t convertido;
        const auto resultado = from_chars(texto.data(), texto.data() + texto.size(), convertido);
        if (resultado.ec == errc{} && resultado.ptr == texto.data() + texto.size()) return convertido;
    } else if (valor.is_number_float()) {
        const auto n = valor.get<double>();
        if (n == trunc(n) && n >= -0x1p63 && n < 0x1p63) return static_cast<int64_t>(n);
    }
    throw runtime_error("Informe um inteiro válido");
}

// valida e converte cada campo que não seja nulo da linha conforme o bsonType definido em modelo.json
Json Mongo::ajustarTipos(const Texto& nome, Json linha) const {
    const auto& meta = modelo.tabela(nome);
    for (auto& [campo, valor] : linha.items()) {
        if (valor.is_null()) continue;
        const auto& tipos = meta.propriedades.at(campo).at("bsonType");
        if (contemTipo(tipos, "int")) {
            valor = lerInteiro(valor);
        } else if (contemTipo(tipos, "double")) {
            if (!valor.is_number()) throw runtime_error("Informe um número em " + campo);
            valor = valor.get<double>();
        } else if (contemTipo(tipos, "date")) {
            if (!valor.is_string()) throw runtime_error("Informe a data como AAAA-MM-DD");
            const auto data = valor.get<Texto>();
            if (data.size() != 10 || data[4] != '-' || data[7] != '-' ||
                data.find_first_not_of("0123456789-") != Texto::npos)
                throw runtime_error("Informe a data como AAAA-MM-DD");
            const auto ano = stoi(data.substr(0, 4));
            const auto mes = stoi(data.substr(5, 2));
            const auto dia = stoi(data.substr(8, 2));
            const auto calendario = chrono::year_month_day(chrono::year(ano),
                chrono::month(static_cast<unsigned>(mes)), chrono::day(static_cast<unsigned>(dia)));
            if (ano < 1 || !calendario.ok()) throw runtime_error("Data inválida em " + campo);
            valor = {{"$date", data + "T00:00:00.000Z"}};
        } else if (contemTipo(tipos, "string")) {
            if (!valor.is_string()) throw runtime_error("Informe um texto em " + campo);
        } else if (contemTipo(tipos, "array")) {
            if (!valor.is_array() || any_of(valor.begin(), valor.end(),
                [](const Json& item) { return !item.is_string() && !item.is_null(); }))
                throw runtime_error("Informe uma lista de textos em " + campo);
        }
    }
    return linha;
}

// valida as chaves estrangeiras onde nome é a tabela filha,  se todas as colunas da chave estrangeira estiverem preenchidas, consulta a coleção pai e lança erro se o registro não existir
void Mongo::conferirReferencias(const Texto& nome, const Json& linha) {
    for (const auto& ref : modelo.referencias) {
        if (ref.filha != nome) continue;
        const auto& pk = modelo.tabela(ref.pai).pk;
        auto chave = Json::object();
        for (size_t i = 0; i < ref.colunas.size(); ++i) {
            const auto campo = linha.value(ref.colunas[i], Json(nullptr));
            if (campo.is_null()) break;
            chave[pk[i]] = campo;
        }
        if (chave.size() != pk.size()) continue;
        if (buscar(ref.pai, chave, {{"limit", 1}}).empty())
            throw runtime_error("Referência inválida em " + nome + "." + juntar(ref.colunas, ", "));
    }
}

// aplica ações referenciais nas coleções filhas quando um registro pai tem sua chave primária alterada ou quando é excluído
void Mongo::ajustarReferencias(const Texto& nome, const Json& anterior, const Json& novo) {
    const auto& pk = modelo.tabela(nome).pk;
    if (!novo.is_null() && selecionar(anterior, pk) == selecionar(novo, pk)) return;
    for (const auto& ref : modelo.referencias) {
        if (ref.pai != nome) continue;
        auto filtro = Json::object();
        auto mudanca = Json::object();
        for (size_t i = 0; i < pk.size(); ++i) {
            filtro[ref.colunas[i]] = anterior.at(pk[i]);
            mudanca[ref.colunas[i]] = novo.is_null() ? Json(nullptr) : novo.at(pk[i]);
        }
        // propaga a nova chave para todos os dependentes
        if (!novo.is_null()) {
            escrever(ref.filha, "atualizar", filtro, {{"$set", mudanca}}, true);
        }
        // chama ajustarReferencias recursivamente em cada dependente e o exclui
        else if (ref.apagar == "cascata") {
            for (const auto& dependente : buscar(ref.filha, filtro)) {
                ajustarReferencias(ref.filha, dependente, nullptr);
                escrever(ref.filha, "excluir", {{"_id", dependente.at("_id")}}, Json::object());
            }
        }
        // impede a exclusão se a FK fizer parte da chave primária da filha senão zera as colunas com null
        else if (ref.apagar == "nulo") {
            const auto& chaveFilha = modelo.tabela(ref.filha).pk;
            const bool tocaChave = any_of(ref.colunas.begin(), ref.colunas.end(),
                [&](const Texto& campo) {
                    return find(chaveFilha.begin(), chaveFilha.end(), campo) != chaveFilha.end();
                });
            if (tocaChave && !buscar(ref.filha, filtro, {{"limit", 1}}).empty())
                throw runtime_error("Exclusão impedida: a referência em " + ref.filha + " integra a chave primária");
            escrever(ref.filha, "atualizar", filtro, {{"$set", mudanca}}, true);
        }
        // bloqueia a exclusão se existir qualquer documento dependente
        else if (!buscar(ref.filha, filtro, {{"limit", 1}}).empty()) {
            throw runtime_error("Exclusão impedida por uma referência em " + ref.filha);
        }
    }
}

// atualiza o documento _controle._id = tabela, para que o gerador de IDs nunca fique atrás de um ID inserido manualmente
void Mongo::avancarContador(const Texto& tabela, const Json& valor) {
    if (!valor.is_null())
        escrever("_controle", "atualizar", {{"_id", tabela}}, {{"$max", {{"ultimo", valor}}}}, false, true);
}

// incrementa ultimo em _controle e retorna o novo valor gerado. Similar a um SEQUENCE do postgres
Json Mongo::proximoIdentificador(const Texto& tabela) {
    const auto chave = Json{{"_id", tabela}};
    escrever("_controle", "atualizar", chave, {{"$inc", {{"ultimo", 1}}}}, false, true);
    return buscar("_controle", chave).front().at("ultimo");
}

// CRUD no MongoDB
Json Mongo::executarCrud(const Operacao& op) {
    // valida nomes de colunas e ajusta tipos de chave e dado
    const auto& meta = modelo.tabela(op.tabela);
    modelo.conferirColunas(op.tabela, op.dados, false);
    if (op.acao != "inserir" && op.acao != "listar") modelo.conferirColunas(op.tabela, op.chave, true);
    const auto chave = ajustarTipos(op.tabela, op.chave);
    const auto dados = ajustarTipos(op.tabela, op.dados);
    // busca documentos ordenados pela chave primária com limit
    if (op.acao == "listar") {
        auto ordem = Json::object();
        for (const auto& k : meta.pk) ordem[k] = 1;
        auto linhas = buscar(op.tabela, Json::object(), {{"sort", ordem}, {"limit", op.limite}});
        for (auto& linha : linhas) linha = limparRetorno(move(linha));
        return linhas;
    }
    // busca 1 documento pela chave lógica
    if (op.acao == "ler") {
        const auto linhas = buscar(op.tabela, chave, {{"limit", 1}});
        return linhas.empty() ? Json(nullptr) : limparRetorno(linhas.front());
    }
    // inserção, atualização e exclusão
    return executarTransacao([&]() -> Json {
        if (op.acao == "inserir") {
            auto linha = dados;
            if (!meta.gerado.empty()) {
                if (!linha.contains(meta.gerado)) linha[meta.gerado] = proximoIdentificador(op.tabela);
                else avancarContador(op.tabela, linha.at(meta.gerado));
            }
            conferirReferencias(op.tabela, linha);
            escrever(op.tabela, "inserir", Json::object(), linha);
            return limparRetorno(buscar(op.tabela, selecionar(linha, meta.pk), {{"limit", 1}}).front());
        }
        const auto linhas = buscar(op.tabela, chave, {{"limit", 1}});
        if (linhas.empty()) return nullptr;
        const auto& antiga = linhas.front();
        const auto porId = Json{{"_id", antiga.at("_id")}};
        if (op.acao == "atualizar") {
            auto novo = antiga;
            novo.update(dados);
            conferirReferencias(op.tabela, novo);
            if (!meta.gerado.empty()) avancarContador(op.tabela, novo.at(meta.gerado));
            escrever(op.tabela, "atualizar", porId, {{"$set", dados}});
            ajustarReferencias(op.tabela, antiga, novo);
            return limparRetorno(buscar(op.tabela, porId, {{"limit", 1}}).front());
        }
        ajustarReferencias(op.tabela, antiga, nullptr);
        escrever(op.tabela, "excluir", porId, Json::object());
        return limparRetorno(antiga);
    });
}

// prepara todo o esquema no MongoDB
void Mongo::configurarColecoes() {
    const auto existentes = listarColecoes();
    if (!existentes.contains("_controle")) executarComando({{"create", "_controle"}});
    escrever("_controle", "atualizar", {{"_id", "integridade"}}, {{"$setOnInsert", {{"versao", 0}}}}, false, true);
    for (const auto& [nome, tabela] : modelo.tabelas) {
        auto campos = tabela.propriedades;
        campos["_id"] = {{"bsonType", "objectId"}};
        const auto schema = Json{{"$jsonSchema", {{"bsonType", "object"},
            {"additionalProperties", false}, {"required", tabela.obrigatorios}, {"properties", campos}}}};
        const auto comando = existentes.contains(nome) ? "collMod" : "create";
        // BSON exige o nome do comando como primeiro campo do documento.
        executarComando({{comando, nome}, {"validator", schema}});
        auto indices = Json::array();
        const auto montarIndice = [](const Lista& colunas, const Texto& rotulo, bool unico) {
            auto camposIndice = Json::object();
            for (const auto& coluna : colunas) camposIndice[coluna] = 1;
            return Json{{"key", camposIndice}, {"name", rotulo}, {"unique", unico}};
        };
        indices.push_back(montarIndice(tabela.pk, "pk", true));
        for (size_t i = 0; i < tabela.unicos.size(); ++i) {
            const auto& unicos = tabela.unicos[i];
            auto indice = montarIndice(unicos, "uq_" + to_string(i + 1), true);
            auto parcial = Json::object();
            for (const auto& campo : unicos) {
                if (find(tabela.obrigatorios.begin(), tabela.obrigatorios.end(), campo) != tabela.obrigatorios.end())
                    continue;
                const auto& regra = tabela.propriedades.at(campo);
                // O validador restringe estes campos a texto ou inteiro. A comparação
                // alcança todos os valores válidos do tipo e exclui os nulos.
                const Json minimo = contemTipo(regra.at("bsonType"), "string") ? Json("") : regra.at("minimum");
                parcial[campo] = {{"$gte", minimo}};
            }
            if (!parcial.empty()) indice["partialFilterExpression"] = parcial;
            indices.push_back(move(indice));
        }
        for (const auto& ref : modelo.referencias)
            if (ref.filha == nome) indices.push_back(montarIndice(ref.colunas, "fk_" + juntar(ref.colunas, "_"), false));
        executarComando({{"createIndexes", nome}, {"indexes", indices}});
    }
}

// importa coleções se não houver algum documento em alguma das coleções, insere todos os documentos ajustando tipos e atualizando contadores de ID
Json Mongo::importar(const map<Texto, Json>& dados) {
    configurarColecoes();
    return executarTransacao([&]() -> Json {
        for (const auto& [tabela, _] : dados) {
            if (!buscar(tabela, Json::object(), {{"limit", 1}}).empty())
                return "MongoDB já contém dados. Documentos preservados.";
        }
        auto contagem = Json::object();
        for (const auto& [nome, linhas] : dados) {
            const auto& gerado = modelo.tabela(nome).gerado;
            for (const auto& linha : linhas) {
                auto doc = ajustarTipos(nome, linha);
                escrever(nome, "inserir", Json::object(), doc);
                if (!gerado.empty()) avancarContador(nome, doc.at(gerado));
            }
            contagem[nome] = linhas.size();
        }
        for (const auto& [nome, linhas] : dados)
            for (const auto& linha : linhas) conferirReferencias(nome, ajustarTipos(nome, linha));
        return contagem;
    });
}

// abre uma transação REPEATABLE READ READ ONLY no PostgreSQL, extrai todas as 16 tabelas de universidade
Json iniciarMongo(const Config& cfg, const Modelo& modelo) {
    Postgres pg(cfg.exigir("PG_DSN"));
    Transacao tx(pg, "BEGIN ISOLATION LEVEL REPEATABLE READ READ ONLY");
    map<Texto, Json> dados;
    for (const auto& [nome, _] : modelo.tabelas)
        dados[nome] = pg.linhas("SELECT row_to_json(t) FROM universidade." + pg.identificador(nome) + " t");
    tx.confirmar();
    Mongo mongo(cfg, modelo);
    return mongo.importar(dados);
}

} // namespace uni
