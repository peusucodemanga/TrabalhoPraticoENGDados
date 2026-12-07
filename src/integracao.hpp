#pragma once

#include "comum.hpp"

namespace uni {

using namespace std;

//instancias criadas pra operacoes futuras, nada demais :D
Json iniciarDw(const Config& cfg);
Json prepararFontes(const Config& cfg, const Modelo& modelo);
Json executarEtl(const Config& cfg, const Modelo& modelo);
Json conferirDw(const Config& cfg);
Json exibirInterfaceHop(const Config& cfg);

} // namespace uni
