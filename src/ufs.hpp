#pragma once

#include "comum.hpp"
#include <cstddef>

namespace uni {

using namespace std;

struct ArquivoUfs {
    Texto nome;
    Texto tipo;
    Texto ano;
    Texto endereco;
};

vector<ArquivoUfs> listarArquivosUfs();
Json baixarArquivosUfs(const Config& cfg);
size_t lerLinhasUfs(const Config& cfg, const ArquivoUfs& arquivo,
                   const function<void(size_t, const Json&)>& receber);
Texto assinaturaArquivosUfs(const Config& cfg);

} // namespace uni
