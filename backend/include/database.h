#ifndef DATABASE_H
#define DATABASE_H

#include <mysql.h>
#include <string>

class Database
{
private:
    MYSQL* connection;
    std::string lastError;

public:
    Database();
    ~Database();

    bool connect(
        const std::string& host,
        const std::string& username,
        const std::string& password,
        const std::string& database,
        unsigned int port
    );

    void disconnect();
    bool isConnected() const;
    std::string getError() const;
};

#endif