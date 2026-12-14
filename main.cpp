#include <iostream>
#include <cstdlib>
#include "database.h"

using namespace std;

int main()
{
    Database db;

    const char* password = getenv("AGRO_DB_PASSWORD");

    cout << "==================================" << endl;
    cout << "       AGROMARCHE - BACKEND       " << endl;
    cout << "==================================" << endl;

    if (password == nullptr || password[0] == '\0')
    {
        cerr << "[ERREUR] Variable AGRO_DB_PASSWORD non definie." << endl;
        return 1;
    }

    cout << "Connexion a MariaDB..." << endl;

    bool success = db.connect(
        "172.24.64.1",
        "agromarche_app",
        password,
        "agromarche_db",
        3307
    );

    if (success)
    {
        cout << "[SUCCES] Connexion a MariaDB reussie !" << endl;
        cout << "Base utilisee : agromarche_db" << endl;

        db.disconnect();

        cout << "Connexion fermee proprement." << endl;
    }
    else
    {
        cerr << "[ERREUR] Connexion impossible !" << endl;
        cerr << db.getError() << endl;
        return 1;
    }

    return 0;
}
