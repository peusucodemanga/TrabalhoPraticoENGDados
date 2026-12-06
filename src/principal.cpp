#include <iostream>

static void mostrarAjuda() {
    std::cout << "Universidade | CRUD e integração acadêmica\n"
              << "Uso: universidade <comando>\n"
              << "  --ajuda          Mostra as opções do programa\n";
}

int main() {
    mostrarAjuda();
    return 0;
}
