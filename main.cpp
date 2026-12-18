#include <iostream>
#include <cstdlib>

#include "database.h"
#include "api.h"

int main()
{
    std::cout << "Demarrage d'AGROMARCHE..." << std::endl;

    // Recuperer le mot de passe MariaDB
    const char* password = std::getenv("AGRO_DB_PASSWORD");

    if (password == nullptr || password[0] == '\0') {
        std::cerr << "Erreur : variable AGRO_DB_PASSWORD introuvable."
                  << std::endl;
        return 1;
    }

    // Creer la connexion a la base de donnees
    Database database;

    if (!database.connect(
        "127.0.0.1",
        "agromarche_app",
        password,
        "agromarche_db",
        3308
    )) {
        std::cerr << "Echec de connexion MariaDB : "
                  << database.getError() << std::endl;
        return 1;
    }

    std::cout << "Connexion MariaDB reussie." << std::endl;

    // Creer et demarrer l'API HTTP
    Api api(database);

    api.start(8081);

    return 0;
}