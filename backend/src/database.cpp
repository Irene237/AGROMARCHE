
#include "database.h"

Database::Database()
{
    connection = nullptr;
    lastError.clear();
}

Database::~Database()
{
    disconnect();
}

bool Database::connect(
    const std::string& host,
    const std::string& username,
    const std::string& password,
    const std::string& database,
    unsigned int port
)
{
    // Fermer une éventuelle ancienne connexion
    disconnect();
    lastError.clear();

    // Initialiser MariaDB
    connection = mysql_init(nullptr);

    if (connection == nullptr)
    {
        lastError = "Impossible d'initialiser MariaDB.";
        return false;
    }

    // Établir la connexion à MariaDB
    if (mysql_real_connect(
        connection,
        host.c_str(),
        username.c_str(),
        password.c_str(),
        database.c_str(),
        port,
        nullptr,
        0
    ) == nullptr)
    {
        lastError = mysql_error(connection);
        disconnect();
        return false;
    }

    // Configurer l'encodage UTF-8
    if (mysql_set_character_set(connection, "utf8mb4") != 0)
    {
        lastError = mysql_error(connection);
        disconnect();
        return false;
    }

    return true;
}

// Fermer la connexion
void Database::disconnect()
{
    if (connection != nullptr)
    {
        mysql_close(connection);
        connection = nullptr;
    }
}

// Vérifier l'état de la connexion
bool Database::isConnected() const
{
    return connection != nullptr;
}

// Récupérer le dernier message d'erreur
std::string Database::getError() const
{
    return lastError;
}