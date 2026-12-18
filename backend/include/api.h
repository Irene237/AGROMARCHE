#ifndef API_H
#define API_H

#include "database.h"
#include <httplib.h>

class Api
{
private:
    Database& database;
    httplib::Server server;

    void configureRoutes();

public:
    explicit Api(Database& db);

    void start(int port);
};

#endif