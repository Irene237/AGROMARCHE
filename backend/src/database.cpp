#include "database.h"

#include <cstdlib>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>
#include <sstream>
#include <iomanip>
#include <algorithm>
#include <limits>
#include <map>
#include <chrono>

#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/crypto.h>

// =====================================================
// FONCTIONS INTERNES
// =====================================================

static bool isBlank(const std::string& value)
{
    return value.find_first_not_of(" \t\n\r") == std::string::npos;
}

// =====================================================
// HASHAGE DU MOT DE PASSE
// =====================================================

static bool hashPassword(
    const std::string& password,
    std::string& passwordHash)
{
    constexpr int ITERATIONS = 600000;
    constexpr int SALT_SIZE = 16;
    constexpr int HASH_SIZE = 32;

    unsigned char salt[SALT_SIZE];
    unsigned char hash[HASH_SIZE];

    if (RAND_bytes(salt, SALT_SIZE) != 1) {
        return false;
    }

    if (PKCS5_PBKDF2_HMAC(
            password.c_str(),
            static_cast<int>(password.size()),
            salt,
            SALT_SIZE,
            ITERATIONS,
            EVP_sha256(),
            HASH_SIZE,
            hash) != 1) {
        return false;
    }

    std::ostringstream result;

    result << "pbkdf2_sha256$"
           << ITERATIONS << "$";

    for (unsigned char c : salt) {
        result << std::hex << std::setw(2)
               << std::setfill('0')
               << static_cast<int>(c);
    }

    result << "$";

    for (unsigned char c : hash) {
        result << std::hex << std::setw(2)
               << std::setfill('0')
               << static_cast<int>(c);
    }

    passwordHash = result.str();

    return true;
}

// =====================================================
// DECODAGE HEXADECIMAL
// =====================================================

static bool decodeHex(
    const std::string& input,
    unsigned char* output)
{
    if (input.size() % 2 != 0) {
        return false;
    }

    for (std::size_t i = 0; i < input.size(); i += 2) {
        unsigned int value = 0;

        std::istringstream converter(input.substr(i, 2));

        converter >> std::hex >> value;

        if (converter.fail() || value > 255) {
            return false;
        }

        output[i / 2] = static_cast<unsigned char>(value);
    }

    return true;
}

// =====================================================
// VERIFICATION DU MOT DE PASSE
// =====================================================

static bool verifyPassword(
    const std::string& password,
    const std::string& storedHash)
{
    std::istringstream stream(storedHash);

    std::string algorithm;
    std::string iterationsText;
    std::string saltHex;
    std::string hashHex;

    if (!std::getline(stream, algorithm, '$') ||
        !std::getline(stream, iterationsText, '$') ||
        !std::getline(stream, saltHex, '$') ||
        !std::getline(stream, hashHex, '$')) {
        return false;
    }

    if (algorithm != "pbkdf2_sha256" ||
        saltHex.size() != 32 ||
        hashHex.size() != 64) {
        return false;
    }

    int iterations = 0;

    try {
        std::size_t position = 0;

        iterations = std::stoi(iterationsText, &position);

        if (position != iterationsText.size()) {
            return false;
        }
    }
    catch (...) {
        return false;
    }

    if (iterations < 1 || iterations > 1000000) {
        return false;
    }

    unsigned char salt[16];
    unsigned char expectedHash[32];
    unsigned char calculatedHash[32];

    if (!decodeHex(saltHex, salt) ||
        !decodeHex(hashHex, expectedHash)) {
        return false;
    }

    if (PKCS5_PBKDF2_HMAC(
            password.c_str(),
            static_cast<int>(password.size()),
            salt,
            sizeof(salt),
            iterations,
            EVP_sha256(),
            sizeof(calculatedHash),
            calculatedHash) != 1) {
        return false;
    }

    return CRYPTO_memcmp(
        expectedHash,
        calculatedHash,
        sizeof(expectedHash)) == 0;
}

// =====================================================
// CONSTRUCTEUR ET DESTRUCTEUR
// =====================================================

Database::Database()
{
    connection = nullptr;
    lastError.clear();
}

Database::~Database()
{
    disconnect();
}

// =====================================================
// CONNEXION MARIADB
// =====================================================

bool Database::connect(
    const char* host,
    const char* user,
    const char* password,
    const char* database,
    unsigned int port)
{
    disconnect();

    lastError.clear();

    connection = mysql_init(nullptr);

    if (connection == nullptr) {
        lastError = "Impossible d'initialiser MariaDB.";
        return false;
    }

    if (mysql_real_connect(
            connection,
            host,
            user,
            password,
            database,
            port,
            nullptr,
            0) == nullptr) {

        lastError = mysql_error(connection);

        disconnect();

        return false;
    }

    if (mysql_set_character_set(connection, "utf8mb4") != 0) {
        lastError = mysql_error(connection);

        disconnect();

        return false;
    }

    return true;
}

// =====================================================
// RECUPERATION DES CATEGORIES
// =====================================================

bool Database::getCategories(std::vector<Category>& categories)
{
    categories.clear();
    lastError.clear();

    if (!isConnected()) {
        lastError = "Aucune connexion a MariaDB.";
        return false;
    }

    const char* query =
        "SELECT id, name, description "
        "FROM categories ORDER BY id ASC";

    if (mysql_query(connection, query) != 0) {
        lastError = mysql_error(connection);
        return false;
    }

    MYSQL_RES* result = mysql_store_result(connection);

    if (result == nullptr) {
        lastError = mysql_error(connection);
        return false;
    }

    MYSQL_ROW row;

    while ((row = mysql_fetch_row(result)) != nullptr) {
        Category category{};

        category.id = std::strtoull(row[0], nullptr, 10);

        category.name = row[1] ? row[1] : "";

        category.description = row[2] ? row[2] : "";

        categories.push_back(category);
    }

    mysql_free_result(result);

    return true;
}

// =====================================================
// RECUPERATION DES PRODUITS
// =====================================================

bool Database::getProducts(
    std::vector<Product>& products,
    unsigned long long merchantId
)
{
    products.clear();
    lastError.clear();

    if (!isConnected()) {
        lastError = "Aucune connexion a MariaDB.";
        return false;
    }

    std::string query =
        "SELECT p.id, p.merchant_id, p.category_id, p.name, "
        "p.description, p.purchase_price, p.selling_price, "
        "p.quantity, p.unit, p.location, p.image, p.status, "
        "u.full_name, c.name "
        "FROM products p "
        "LEFT JOIN users u ON u.id = p.merchant_id "
        "LEFT JOIN categories c ON c.id = p.category_id";

    if (merchantId > 0) {
        query += " WHERE p.merchant_id = " + std::to_string(merchantId);
    }

    query += " ORDER BY p.id ASC";

    if (mysql_query(connection, query.c_str()) != 0) {
        lastError = mysql_error(connection);
        return false;
    }

    MYSQL_RES* result = mysql_store_result(connection);

    if (result == nullptr) {
        lastError = mysql_error(connection);
        return false;
    }

    MYSQL_ROW row;

    while ((row = mysql_fetch_row(result)) != nullptr) {
        Product product{};

        product.id = std::strtoull(row[0], nullptr, 10);

        product.merchantId = std::strtoull(row[1], nullptr, 10);

        product.categoryId = row[2]
            ? std::strtoull(row[2], nullptr, 10)
            : 0;

        product.name = row[3] ? row[3] : "";

        product.description = row[4] ? row[4] : "";

        product.purchasePrice = row[5]
            ? std::strtod(row[5], nullptr) : 0.0;

        product.sellingPrice = row[6]
            ? std::strtod(row[6], nullptr) : 0.0;

        product.quantity = row[7]
            ? std::strtod(row[7], nullptr) : 0.0;

        product.unit = row[8] ? row[8] : "";

        product.location = row[9] ? row[9] : "";

        product.image = row[10] ? row[10] : "";

        product.status = row[11] ? row[11] : "";
        product.merchantName = row[12] ? row[12] : "";
        product.categoryName = row[13] ? row[13] : "";

        products.push_back(product);
    }

    mysql_free_result(result);

    return true;
}


// =====================================================
// GESTION DES FAVORIS CLIENT
// =====================================================

bool Database::getFavorites(
    unsigned long long clientId,
    std::vector<Product>& products)
{
    products.clear();
    lastError.clear();

    if (!isConnected() || clientId == 0) {
        lastError = "Identifiant client invalide.";
        return false;
    }

    std::string query =
        "SELECT p.id, p.merchant_id, p.category_id, p.name, "
        "p.description, p.purchase_price, p.selling_price, "
        "p.quantity, p.unit, p.location, p.image, p.status, "
        "u.full_name, c.name "
        "FROM favorites f "
        "JOIN products p ON p.id = f.product_id "
        "JOIN users client ON client.id = f.client_id "
        "LEFT JOIN users u ON u.id = p.merchant_id "
        "LEFT JOIN categories c ON c.id = p.category_id "
        "WHERE f.client_id = " + std::to_string(clientId) +
        " AND client.role = 'client' AND client.is_active = 1 "
        "ORDER BY f.created_at DESC";

    if (mysql_query(connection, query.c_str()) != 0) {
        lastError = mysql_error(connection);
        return false;
    }

    MYSQL_RES* result = mysql_store_result(connection);
    if (!result) {
        lastError = mysql_error(connection);
        return false;
    }

    MYSQL_ROW row;
    while ((row = mysql_fetch_row(result)) != nullptr) {
        Product product{};

        product.id = row[0] ? std::strtoull(row[0], nullptr, 10) : 0;
        product.merchantId = row[1] ? std::strtoull(row[1], nullptr, 10) : 0;
        product.categoryId = row[2] ? std::strtoull(row[2], nullptr, 10) : 0;
        product.name = row[3] ? row[3] : "";
        product.description = row[4] ? row[4] : "";
        product.purchasePrice = row[5] ? std::strtod(row[5], nullptr) : 0.0;
        product.sellingPrice = row[6] ? std::strtod(row[6], nullptr) : 0.0;
        product.quantity = row[7] ? std::strtod(row[7], nullptr) : 0.0;
        product.unit = row[8] ? row[8] : "";
        product.location = row[9] ? row[9] : "";
        product.image = row[10] ? row[10] : "";
        product.status = row[11] ? row[11] : "";
        product.merchantName = row[12] ? row[12] : "";
        product.categoryName = row[13] ? row[13] : "";

        products.push_back(product);
    }

    mysql_free_result(result);
    return true;
}

bool Database::addFavorite(
    unsigned long long clientId,
    unsigned long long productId)
{
    lastError.clear();

    if (!isConnected() || clientId == 0 || productId == 0) {
        lastError = "Identifiants invalides.";
        return false;
    }

    std::string query =
        "INSERT IGNORE INTO favorites (client_id, product_id) "
        "SELECT " + std::to_string(clientId) + ", " +
        std::to_string(productId) +
        " FROM DUAL "
        "WHERE EXISTS (SELECT 1 FROM users "
        "WHERE id = " + std::to_string(clientId) +
        " AND role = 'client' AND is_active = 1) "
        "AND EXISTS (SELECT 1 FROM products "
        "WHERE id = " + std::to_string(productId) + ")";

    if (mysql_query(connection, query.c_str()) != 0) {
        lastError = mysql_error(connection);
        return false;
    }

    return true;
}

bool Database::removeFavorite(
    unsigned long long clientId,
    unsigned long long productId)
{
    lastError.clear();

    if (!isConnected() || clientId == 0 || productId == 0) {
        lastError = "Identifiants invalides.";
        return false;
    }

    std::string query =
        "DELETE FROM favorites WHERE client_id = " +
        std::to_string(clientId) +
        " AND product_id = " + std::to_string(productId);

    if (mysql_query(connection, query.c_str()) != 0) {
        lastError = mysql_error(connection);
        return false;
    }

    return true;
}

// =====================================================
// AJOUT D'UN PRODUIT
// =====================================================

bool Database::addProduct(const Product& product)
{
    lastError.clear();

    if (!isConnected()) {
        lastError = "Aucune connexion a MariaDB.";
        return false;
    }

    if (product.merchantId == 0 ||
        product.categoryId == 0 ||
        isBlank(product.name) ||
        isBlank(product.unit)) {

        lastError = "Certains champs obligatoires sont manquants.";

        return false;
    }

    if (product.name.size() > 150 ||
        product.unit.size() > 30 ||
        product.location.size() > 255 ||
        product.image.size() > 255 ||
        product.description.size() > 65535) {

        lastError = "Un champ depasse la longueur maximale autorisee.";

        return false;
    }

    if (!std::isfinite(product.purchasePrice) ||
        !std::isfinite(product.sellingPrice) ||
        !std::isfinite(product.quantity) ||
        product.purchasePrice < 0 ||
        product.sellingPrice < 0 ||
        product.quantity < 0 ||
        product.purchasePrice > 9999999999.99 ||
        product.sellingPrice > 9999999999.99 ||
        product.quantity > 99999999.99) {

        lastError = "Les valeurs numeriques sont invalides.";

        return false;
    }

    if (product.status != "disponible" &&
        product.status != "indisponible" &&
        product.status != "epuise") {

        lastError = "Statut du produit invalide.";

        return false;
    }

    const char* query =
        "INSERT INTO products "
        "(merchant_id, category_id, name, description, "
        "purchase_price, selling_price, quantity, "
        "unit, location, image, status) "
        "SELECT ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ? "
        "WHERE EXISTS ("
        "SELECT 1 FROM users "
        "WHERE id = ? AND role = 'commercant' AND is_active = 1"
        ")";

    MYSQL_STMT* statement = mysql_stmt_init(connection);

    if (!statement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(
            statement,
            query,
            static_cast<unsigned long>(strlen(query))) != 0) {

        lastError = mysql_stmt_error(statement);

        mysql_stmt_close(statement);

        return false;
    }

    MYSQL_BIND p[12] = {};

    unsigned long long merchantId = product.merchantId;

    unsigned long long categoryId = product.categoryId;

    double purchasePrice = product.purchasePrice;

    double sellingPrice = product.sellingPrice;

    double quantity = product.quantity;

    const std::string* values[] = {
        &product.name,
        &product.description,
        &product.unit,
        &product.location,
        &product.image,
        &product.status
    };

    unsigned long lengths[6] = {};

    p[0].buffer_type = MYSQL_TYPE_LONGLONG;
    p[0].buffer = &merchantId;
    p[0].is_unsigned = 1;

    p[1].buffer_type = MYSQL_TYPE_LONGLONG;
    p[1].buffer = &categoryId;
    p[1].is_unsigned = 1;

    p[2].buffer_type = MYSQL_TYPE_STRING;
    p[2].buffer = const_cast<char*>(values[0]->c_str());

    lengths[0] = values[0]->size();

    p[2].length = &lengths[0];
    p[2].buffer_length = lengths[0];

    p[3].buffer_type = MYSQL_TYPE_STRING;
    p[3].buffer = const_cast<char*>(values[1]->c_str());

    lengths[1] = values[1]->size();

    p[3].length = &lengths[1];
    p[3].buffer_length = lengths[1];

    p[4].buffer_type = MYSQL_TYPE_DOUBLE;
    p[4].buffer = &purchasePrice;

    p[5].buffer_type = MYSQL_TYPE_DOUBLE;
    p[5].buffer = &sellingPrice;

    p[6].buffer_type = MYSQL_TYPE_DOUBLE;
    p[6].buffer = &quantity;

    for (int i = 2; i < 6; ++i) {
        int index = i + 5;

        p[index].buffer_type = MYSQL_TYPE_STRING;

        p[index].buffer = const_cast<char*>(values[i]->c_str());

        lengths[i] = values[i]->size();

        p[index].length = &lengths[i];

        p[index].buffer_length = lengths[i];
    }

    p[11].buffer_type = MYSQL_TYPE_LONGLONG;
    p[11].buffer = &merchantId;
    p[11].is_unsigned = 1;

    if (mysql_stmt_bind_param(statement, p) != 0 ||
        mysql_stmt_execute(statement) != 0) {

        lastError = mysql_stmt_error(statement);

        mysql_stmt_close(statement);

        return false;
    }

    bool success = mysql_stmt_affected_rows(statement) == 1;

    if (!success) {
        lastError = "Commercant invalide ou categorie incorrecte.";
    }

    mysql_stmt_close(statement);

    return success;
}


// =====================================================
// MODIFICATION D'UN PRODUIT
// =====================================================

bool Database::updateProduct(
    unsigned long long productId,
    unsigned long long merchantId,
    const Product& product)
{
    lastError.clear();

    if (!isConnected()) {
        lastError = "Aucune connexion a MariaDB.";
        return false;
    }

    if (productId == 0 ||
        merchantId == 0 ||
        product.categoryId == 0 ||
        isBlank(product.name) ||
        isBlank(product.unit)) {
        lastError = "Certains champs obligatoires sont manquants.";
        return false;
    }

    if (product.name.size() > 150 ||
        product.unit.size() > 30 ||
        product.location.size() > 255 ||
        product.image.size() > 255 ||
        product.description.size() > 65535) {
        lastError = "Un champ depasse la longueur maximale autorisee.";
        return false;
    }

    if (!std::isfinite(product.purchasePrice) ||
        !std::isfinite(product.sellingPrice) ||
        !std::isfinite(product.quantity) ||
        product.purchasePrice < 0 ||
        product.sellingPrice < 0 ||
        product.quantity < 0 ||
        product.purchasePrice > 9999999999.99 ||
        product.sellingPrice > 9999999999.99 ||
        product.quantity > 99999999.99) {
        lastError = "Les valeurs numeriques sont invalides.";
        return false;
    }

    if (product.status != "disponible" &&
        product.status != "indisponible" &&
        product.status != "epuise") {
        lastError = "Statut du produit invalide.";
        return false;
    }

    const char* query =
        "UPDATE products SET "
        "category_id = ?, name = ?, description = ?, "
        "purchase_price = ?, selling_price = ?, quantity = ?, "
        "unit = ?, location = ?, image = ?, status = ? "
        "WHERE id = ? AND merchant_id = ? "
        "AND EXISTS ("
        "SELECT 1 FROM users "
        "WHERE id = ? AND role = 'commercant' AND is_active = 1"
        ")";

    MYSQL_STMT* statement = mysql_stmt_init(connection);

    if (!statement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(
            statement,
            query,
            static_cast<unsigned long>(strlen(query))) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    MYSQL_BIND params[13] = {};

    unsigned long long categoryId = product.categoryId;
    unsigned long long id = productId;
    unsigned long long ownerId = merchantId;

    double purchasePrice = product.purchasePrice;
    double sellingPrice = product.sellingPrice;
    double quantity = product.quantity;

    const std::string* values[] = {
        &product.name,
        &product.description,
        &product.unit,
        &product.location,
        &product.image,
        &product.status
    };

    unsigned long lengths[6] = {};

    params[0].buffer_type = MYSQL_TYPE_LONGLONG;
    params[0].buffer = &categoryId;
    params[0].is_unsigned = 1;

    for (int i = 0; i < 2; ++i) {
        int index = i + 1;

        params[index].buffer_type = MYSQL_TYPE_STRING;
        params[index].buffer =
            const_cast<char*>(values[i]->c_str());

        lengths[i] = values[i]->size();
        params[index].length = &lengths[i];
        params[index].buffer_length = lengths[i];
    }

    params[3].buffer_type = MYSQL_TYPE_DOUBLE;
    params[3].buffer = &purchasePrice;

    params[4].buffer_type = MYSQL_TYPE_DOUBLE;
    params[4].buffer = &sellingPrice;

    params[5].buffer_type = MYSQL_TYPE_DOUBLE;
    params[5].buffer = &quantity;

    for (int i = 2; i < 6; ++i) {
        int index = i + 4;

        params[index].buffer_type = MYSQL_TYPE_STRING;
        params[index].buffer =
            const_cast<char*>(values[i]->c_str());

        lengths[i] = values[i]->size();
        params[index].length = &lengths[i];
        params[index].buffer_length = lengths[i];
    }

    params[10].buffer_type = MYSQL_TYPE_LONGLONG;
    params[10].buffer = &id;
    params[10].is_unsigned = 1;

    params[11].buffer_type = MYSQL_TYPE_LONGLONG;
    params[11].buffer = &ownerId;
    params[11].is_unsigned = 1;

    params[12].buffer_type = MYSQL_TYPE_LONGLONG;
    params[12].buffer = &ownerId;
    params[12].is_unsigned = 1;

    if (mysql_stmt_bind_param(statement, params) != 0 ||
        mysql_stmt_execute(statement) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    bool success = mysql_stmt_affected_rows(statement) == 1;

    mysql_stmt_close(statement);

    // Une modification sans changement de valeur peut affecter 0 ligne.
    // On verifie alors que le produit appartient bien au commercant.
    if (!success) {
        const char* checkQuery =
            "SELECT p.id FROM products p "
            "INNER JOIN users u ON u.id = p.merchant_id "
            "WHERE p.id = ? AND p.merchant_id = ? "
            "AND u.role = 'commercant' AND u.is_active = 1";

        MYSQL_STMT* check = mysql_stmt_init(connection);

        if (!check) {
            lastError = mysql_error(connection);
            return false;
        }

        if (mysql_stmt_prepare(
                check,
                checkQuery,
                static_cast<unsigned long>(strlen(checkQuery))) != 0) {
            lastError = mysql_stmt_error(check);
            mysql_stmt_close(check);
            return false;
        }

        MYSQL_BIND checkParams[2] = {};

        checkParams[0].buffer_type = MYSQL_TYPE_LONGLONG;
        checkParams[0].buffer = &id;
        checkParams[0].is_unsigned = 1;

        checkParams[1].buffer_type = MYSQL_TYPE_LONGLONG;
        checkParams[1].buffer = &ownerId;
        checkParams[1].is_unsigned = 1;

        if (mysql_stmt_bind_param(check, checkParams) != 0 ||
            mysql_stmt_execute(check) != 0 ||
            mysql_stmt_store_result(check) != 0) {
            lastError = mysql_stmt_error(check);
            mysql_stmt_close(check);
            return false;
        }

        success = mysql_stmt_num_rows(check) > 0;
        mysql_stmt_close(check);
    }

    if (!success) {
        lastError = "Produit introuvable ou non autorise.";
    }

    return success;
}

// =====================================================
// INSCRIPTION D'UN CULTIVATEUR
// =====================================================

bool Database::registerCultivator(
    const std::string& fullName,
    const std::string& email,
    const std::string& phone,
    const std::string& password,
    const std::string& farmName,
    const std::string& location)
{
    lastError.clear();

    if (!isConnected()) {
        lastError = "Aucune connexion a MariaDB.";
        return false;
    }

    if (isBlank(fullName) ||
        isBlank(email) ||
        isBlank(phone) ||
        isBlank(password) ||
        isBlank(farmName) ||
        isBlank(location)) {

        lastError = "Tous les champs obligatoires doivent etre renseignes.";

        return false;
    }

    if (fullName.size() > 150 ||
        email.size() > 150 ||
        phone.size() > 30 ||
        farmName.size() > 150 ||
        location.size() > 255 ||
        password.size() < 8 ||
        password.size() > 1024) {

        lastError = "Un champ est invalide ou trop long.";

        return false;
    }

    std::size_t at = email.find('@');

    std::size_t dot = email.find('.', at);

    if (at == std::string::npos ||
        at == 0 ||
        dot == std::string::npos ||
        dot <= at + 1 ||
        dot == email.size() - 1 ||
        email.find_first_of(" \t\n\r") != std::string::npos) {

        lastError = "Adresse e-mail invalide.";

        return false;
    }

    std::string passwordHash;

    if (!hashPassword(password, passwordHash)) {
        lastError = "Impossible de securiser le mot de passe.";
        return false;
    }

    if (mysql_query(connection, "START TRANSACTION") != 0) {
        lastError = mysql_error(connection);
        return false;
    }

    auto rollback = [&]() {
        mysql_rollback(connection);
    };

    const char* userQuery =
        "INSERT INTO users "
        "(full_name, email, phone, password_hash, role) "
        "VALUES (?, ?, ?, ?, 'cultivateur')";

    MYSQL_STMT* userStatement = mysql_stmt_init(connection);

    if (!userStatement) {
        lastError = mysql_error(connection);

        rollback();

        return false;
    }

    if (mysql_stmt_prepare(
            userStatement,
            userQuery,
            static_cast<unsigned long>(strlen(userQuery))) != 0) {

        lastError = mysql_stmt_error(userStatement);

        mysql_stmt_close(userStatement);

        rollback();

        return false;
    }

    MYSQL_BIND up[4] = {};

    const std::string* userValues[] = {
        &fullName,
        &email,
        &phone,
        &passwordHash
    };

    unsigned long userLengths[4] = {};

    for (int i = 0; i < 4; ++i) {
        up[i].buffer_type = MYSQL_TYPE_STRING;

        up[i].buffer = const_cast<char*>(userValues[i]->c_str());

        userLengths[i] = userValues[i]->size();

        up[i].length = &userLengths[i];

        up[i].buffer_length = userLengths[i];
    }

    if (mysql_stmt_bind_param(userStatement, up) != 0 ||
        mysql_stmt_execute(userStatement) != 0) {

        unsigned int errorCode = mysql_stmt_errno(userStatement);

        lastError = errorCode == 1062
            ? "Cette adresse e-mail ou ce numero de telephone est deja utilise."
            : mysql_stmt_error(userStatement);

        mysql_stmt_close(userStatement);

        rollback();

        return false;
    }

    mysql_stmt_close(userStatement);

    unsigned long long userId = mysql_insert_id(connection);

    if (userId == 0) {
        lastError = "Impossible de recuperer l'identifiant du compte.";

        rollback();

        return false;
    }

    const char* profileQuery =
        "INSERT INTO cultivator_profiles "
        "(user_id, farm_name, location) VALUES (?, ?, ?)";

    MYSQL_STMT* profileStatement = mysql_stmt_init(connection);

    if (!profileStatement) {
        lastError = mysql_error(connection);

        rollback();

        return false;
    }

    if (mysql_stmt_prepare(
            profileStatement,
            profileQuery,
            static_cast<unsigned long>(strlen(profileQuery))) != 0) {

        lastError = mysql_stmt_error(profileStatement);

        mysql_stmt_close(profileStatement);

        rollback();

        return false;
    }

    MYSQL_BIND pp[3] = {};

    unsigned long farmLength = farmName.size();

    unsigned long locationLength = location.size();

    pp[0].buffer_type = MYSQL_TYPE_LONGLONG;
    pp[0].buffer = &userId;
    pp[0].is_unsigned = 1;

    pp[1].buffer_type = MYSQL_TYPE_STRING;
    pp[1].buffer = const_cast<char*>(farmName.c_str());
    pp[1].length = &farmLength;
    pp[1].buffer_length = farmLength;

    pp[2].buffer_type = MYSQL_TYPE_STRING;
    pp[2].buffer = const_cast<char*>(location.c_str());
    pp[2].length = &locationLength;
    pp[2].buffer_length = locationLength;

    if (mysql_stmt_bind_param(profileStatement, pp) != 0 ||
        mysql_stmt_execute(profileStatement) != 0) {

        lastError = mysql_stmt_error(profileStatement);

        mysql_stmt_close(profileStatement);

        rollback();

        return false;
    }

    mysql_stmt_close(profileStatement);

    if (mysql_commit(connection) != 0) {
        lastError = mysql_error(connection);

        rollback();

        return false;
    }

    return true;
}


// =====================================================
// INSCRIPTION D'UN COMMERCANT
// =====================================================

bool Database::registerMerchant(
    const std::string& fullName,
    const std::string& email,
    const std::string& phone,
    const std::string& password,
    const std::string& businessName,
    const std::string& businessType,
    const std::string& location,
    unsigned long long& userId)
{
    lastError.clear();
    userId = 0;

    if (!isConnected()) {
        lastError = "Aucune connexion a MariaDB.";
        return false;
    }

    if (isBlank(fullName) ||
        isBlank(email) ||
        isBlank(phone) ||
        isBlank(password) ||
        isBlank(businessName) ||
        isBlank(businessType) ||
        isBlank(location)) {
        lastError = "Tous les champs obligatoires doivent etre renseignes.";
        return false;
    }

    if (fullName.size() > 150 ||
        email.size() > 150 ||
        phone.size() > 30 ||
        password.size() < 8 ||
        password.size() > 1024 ||
        businessName.size() > 150 ||
        businessType.size() > 30 ||
        location.size() > 255) {
        lastError = "Un champ est invalide ou trop long.";
        return false;
    }

    if (businessType != "grossiste" &&
        businessType != "detail" &&
        businessType != "revendeur" &&
        businessType != "autre") {
        lastError = "Le type d'activite selectionne est invalide.";
        return false;
    }

    std::size_t at = email.find('@');
    std::size_t dot = email.find('.', at);

    if (at == std::string::npos ||
        at == 0 ||
        dot == std::string::npos ||
        dot <= at + 1 ||
        dot == email.size() - 1 ||
        email.find_first_of(" \t\n\r") != std::string::npos) {
        lastError = "Adresse e-mail invalide.";
        return false;
    }

    std::string passwordHash;

    if (!hashPassword(password, passwordHash)) {
        lastError = "Impossible de securiser le mot de passe.";
        return false;
    }

    if (mysql_query(connection, "START TRANSACTION") != 0) {
        lastError = mysql_error(connection);
        return false;
    }

    auto rollback = [&]() {
        mysql_rollback(connection);
    };

    const char* userQuery =
        "INSERT INTO users "
        "(full_name, email, phone, password_hash, role) "
        "VALUES (?, ?, ?, ?, 'commercant')";

    MYSQL_STMT* userStatement = mysql_stmt_init(connection);

    if (!userStatement) {
        lastError = mysql_error(connection);
        rollback();
        return false;
    }

    if (mysql_stmt_prepare(
            userStatement,
            userQuery,
            static_cast<unsigned long>(strlen(userQuery))) != 0) {
        lastError = mysql_stmt_error(userStatement);
        mysql_stmt_close(userStatement);
        rollback();
        return false;
    }

    MYSQL_BIND up[4] = {};

    const std::string* userValues[] = {
        &fullName, &email, &phone, &passwordHash
    };

    unsigned long userLengths[4] = {};

    for (int i = 0; i < 4; ++i) {
        up[i].buffer_type = MYSQL_TYPE_STRING;
        up[i].buffer = const_cast<char*>(userValues[i]->c_str());
        userLengths[i] = static_cast<unsigned long>(userValues[i]->size());
        up[i].length = &userLengths[i];
        up[i].buffer_length = userLengths[i];
    }

    if (mysql_stmt_bind_param(userStatement, up) != 0 ||
        mysql_stmt_execute(userStatement) != 0) {
        unsigned int errorCode = mysql_stmt_errno(userStatement);

        lastError = errorCode == 1062
            ? "Cette adresse e-mail ou ce numero de telephone est deja utilise."
            : mysql_stmt_error(userStatement);

        mysql_stmt_close(userStatement);
        rollback();
        return false;
    }

    mysql_stmt_close(userStatement);

    unsigned long long newUserId = mysql_insert_id(connection);

    if (newUserId == 0) {
        lastError = "Impossible de recuperer l'identifiant du compte.";
        rollback();
        return false;
    }

    const char* profileQuery =
        "INSERT INTO merchant_profiles "
        "(user_id, business_name, business_type, location) "
        "VALUES (?, ?, ?, ?)";

    MYSQL_STMT* profileStatement = mysql_stmt_init(connection);

    if (!profileStatement) {
        lastError = mysql_error(connection);
        rollback();
        return false;
    }

    if (mysql_stmt_prepare(
            profileStatement,
            profileQuery,
            static_cast<unsigned long>(strlen(profileQuery))) != 0) {
        lastError = mysql_stmt_error(profileStatement);
        mysql_stmt_close(profileStatement);
        rollback();
        return false;
    }

    MYSQL_BIND pp[4] = {};

    unsigned long businessNameLength =
        static_cast<unsigned long>(businessName.size());
    unsigned long businessTypeLength =
        static_cast<unsigned long>(businessType.size());
    unsigned long locationLength =
        static_cast<unsigned long>(location.size());

    pp[0].buffer_type = MYSQL_TYPE_LONGLONG;
    pp[0].buffer = &newUserId;
    pp[0].is_unsigned = 1;

    pp[1].buffer_type = MYSQL_TYPE_STRING;
    pp[1].buffer = const_cast<char*>(businessName.c_str());
    pp[1].length = &businessNameLength;
    pp[1].buffer_length = businessNameLength;

    pp[2].buffer_type = MYSQL_TYPE_STRING;
    pp[2].buffer = const_cast<char*>(businessType.c_str());
    pp[2].length = &businessTypeLength;
    pp[2].buffer_length = businessTypeLength;

    pp[3].buffer_type = MYSQL_TYPE_STRING;
    pp[3].buffer = const_cast<char*>(location.c_str());
    pp[3].length = &locationLength;
    pp[3].buffer_length = locationLength;

    if (mysql_stmt_bind_param(profileStatement, pp) != 0 ||
        mysql_stmt_execute(profileStatement) != 0) {
        lastError = mysql_stmt_error(profileStatement);
        mysql_stmt_close(profileStatement);
        rollback();
        return false;
    }

    mysql_stmt_close(profileStatement);

    if (mysql_commit(connection) != 0) {
        lastError = mysql_error(connection);
        rollback();
        return false;
    }

    userId = newUserId;
    return true;
}


// =====================================================
// INSCRIPTION D'UN CLIENT
// =====================================================

bool Database::registerClient(
    const std::string& fullName,
    const std::string& email,
    const std::string& phone,
    const std::string& password,
    const std::string& address,
    const std::string& city,
    unsigned long long& createdUserId)
{
    lastError.clear();

    if (!isConnected()) {
        lastError = "Aucune connexion a MariaDB.";
        return false;
    }

    if (isBlank(fullName) ||
        isBlank(email) ||
        isBlank(phone) ||
        isBlank(password) ||
        isBlank(address)) {
        lastError = "Tous les champs obligatoires doivent etre renseignes.";
        return false;
    }

    if (fullName.size() > 150 ||
        email.size() > 150 ||
        phone.size() > 30 ||
        password.size() < 8 ||
        password.size() > 1024 ||
        address.size() > 5000 ||
        city.size() > 100) {
        lastError = "Un champ est invalide ou trop long.";
        return false;
    }

    std::size_t at = email.find('@');
    std::size_t dot = email.find('.', at);

    if (at == std::string::npos ||
        at == 0 ||
        dot == std::string::npos ||
        dot <= at + 1 ||
        dot == email.size() - 1 ||
        email.find_first_of(" \t\n\r") != std::string::npos) {
        lastError = "Adresse e-mail invalide.";
        return false;
    }

    std::string passwordHash;

    if (!hashPassword(password, passwordHash)) {
        lastError = "Impossible de securiser le mot de passe.";
        return false;
    }

    if (mysql_query(connection, "START TRANSACTION") != 0) {
        lastError = mysql_error(connection);
        return false;
    }

    auto rollback = [&]() {
        mysql_rollback(connection);
    };

    // 1. CREATION DU COMPTE UTILISATEUR

    const char* userQuery =
        "INSERT INTO users "
        "(full_name, email, phone, password_hash, role) "
        "VALUES (?, ?, ?, ?, 'client')";

    MYSQL_STMT* userStatement = mysql_stmt_init(connection);

    if (!userStatement) {
        lastError = mysql_error(connection);
        rollback();
        return false;
    }

    if (mysql_stmt_prepare(
            userStatement,
            userQuery,
            static_cast<unsigned long>(strlen(userQuery))) != 0) {
        lastError = mysql_stmt_error(userStatement);
        mysql_stmt_close(userStatement);
        rollback();
        return false;
    }

    MYSQL_BIND userBindings[4] = {};
    const std::string* userValues[] = {
        &fullName, &email, &phone, &passwordHash
    };
    unsigned long userLengths[4] = {};

    for (int i = 0; i < 4; ++i) {
        userBindings[i].buffer_type = MYSQL_TYPE_STRING;
        userBindings[i].buffer =
            const_cast<char*>(userValues[i]->c_str());
        userLengths[i] =
            static_cast<unsigned long>(userValues[i]->size());
        userBindings[i].length = &userLengths[i];
        userBindings[i].buffer_length = userLengths[i];
    }

    if (mysql_stmt_bind_param(userStatement, userBindings) != 0 ||
        mysql_stmt_execute(userStatement) != 0) {
        unsigned int errorCode = mysql_stmt_errno(userStatement);

        lastError = errorCode == 1062
            ? "Cette adresse e-mail ou ce numero de telephone est deja utilise."
            : mysql_stmt_error(userStatement);

        mysql_stmt_close(userStatement);
        rollback();
        return false;
    }

    mysql_stmt_close(userStatement);

    unsigned long long userId = mysql_insert_id(connection);

    if (userId == 0) {
        lastError = "Impossible de recuperer l'identifiant du compte.";
        rollback();
        return false;
    }

    // 2. CREATION DU PROFIL CLIENT

    const char* profileQuery =
        "INSERT INTO client_profiles "
        "(user_id, preferred_location) VALUES (?, ?)";

    MYSQL_STMT* profileStatement = mysql_stmt_init(connection);

    if (!profileStatement) {
        lastError = mysql_error(connection);
        rollback();
        return false;
    }

    if (mysql_stmt_prepare(
            profileStatement,
            profileQuery,
            static_cast<unsigned long>(strlen(profileQuery))) != 0) {
        lastError = mysql_stmt_error(profileStatement);
        mysql_stmt_close(profileStatement);
        rollback();
        return false;
    }

    MYSQL_BIND profileBindings[2] = {};
    unsigned long cityLength = static_cast<unsigned long>(city.size());

    profileBindings[0].buffer_type = MYSQL_TYPE_LONGLONG;
    profileBindings[0].buffer = &userId;
    profileBindings[0].is_unsigned = 1;

    profileBindings[1].buffer_type = MYSQL_TYPE_STRING;
    profileBindings[1].buffer = const_cast<char*>(city.c_str());
    profileBindings[1].length = &cityLength;
    profileBindings[1].buffer_length = cityLength;

    if (mysql_stmt_bind_param(profileStatement, profileBindings) != 0 ||
        mysql_stmt_execute(profileStatement) != 0) {
        lastError = mysql_stmt_error(profileStatement);
        mysql_stmt_close(profileStatement);
        rollback();
        return false;
    }

    mysql_stmt_close(profileStatement);

    // 3. ENREGISTREMENT DE L'ADRESSE PRINCIPALE

    const char* addressQuery =
        "INSERT INTO addresses "
        "(client_id, label, address, city, is_default) "
        "VALUES (?, 'Adresse principale', ?, ?, 1)";

    MYSQL_STMT* addressStatement = mysql_stmt_init(connection);

    if (!addressStatement) {
        lastError = mysql_error(connection);
        rollback();
        return false;
    }

    if (mysql_stmt_prepare(
            addressStatement,
            addressQuery,
            static_cast<unsigned long>(strlen(addressQuery))) != 0) {
        lastError = mysql_stmt_error(addressStatement);
        mysql_stmt_close(addressStatement);
        rollback();
        return false;
    }

    MYSQL_BIND addressBindings[3] = {};
    unsigned long addressLength =
        static_cast<unsigned long>(address.size());

    addressBindings[0].buffer_type = MYSQL_TYPE_LONGLONG;
    addressBindings[0].buffer = &userId;
    addressBindings[0].is_unsigned = 1;

    addressBindings[1].buffer_type = MYSQL_TYPE_STRING;
    addressBindings[1].buffer = const_cast<char*>(address.c_str());
    addressBindings[1].length = &addressLength;
    addressBindings[1].buffer_length = addressLength;

    addressBindings[2].buffer_type = MYSQL_TYPE_STRING;
    addressBindings[2].buffer = const_cast<char*>(city.c_str());
    addressBindings[2].length = &cityLength;
    addressBindings[2].buffer_length = cityLength;

    if (mysql_stmt_bind_param(addressStatement, addressBindings) != 0 ||
        mysql_stmt_execute(addressStatement) != 0) {
        lastError = mysql_stmt_error(addressStatement);
        mysql_stmt_close(addressStatement);
        rollback();
        return false;
    }

    mysql_stmt_close(addressStatement);

    if (mysql_commit(connection) != 0) {
        lastError = mysql_error(connection);
        rollback();
        return false;
    }

    createdUserId = userId;

    return true;
}

// =====================================================
// AUTHENTIFICATION
// =====================================================

bool Database::authenticateUser(
    const std::string& identifier,
    const std::string& password,
    AuthenticatedUser& user)
{
    lastError.clear();

    if (!isConnected()) {
        lastError = "Aucune connexion a MariaDB.";
        return false;
    }

    if (isBlank(identifier) ||
        isBlank(password) ||
        identifier.size() > 150 ||
        password.size() > 1024) {

        lastError = "Identifiant ou mot de passe invalide.";

        return false;
    }

    const char* query =
        "SELECT id, full_name, email, phone, password_hash, role, is_active "
        "FROM users WHERE email = ? OR phone = ? LIMIT 1";

    MYSQL_STMT* statement = mysql_stmt_init(connection);

    if (!statement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(
            statement,
            query,
            static_cast<unsigned long>(strlen(query))) != 0) {

        lastError = mysql_stmt_error(statement);

        mysql_stmt_close(statement);

        return false;
    }

    MYSQL_BIND params[2] = {};

    unsigned long identifierLength = identifier.size();

    for (int i = 0; i < 2; ++i) {
        params[i].buffer_type = MYSQL_TYPE_STRING;

        params[i].buffer = const_cast<char*>(identifier.c_str());

        params[i].buffer_length = identifierLength;

        params[i].length = &identifierLength;
    }

    if (mysql_stmt_bind_param(statement, params) != 0 ||
        mysql_stmt_execute(statement) != 0 ||
        mysql_stmt_store_result(statement) != 0) {

        lastError = mysql_stmt_error(statement);

        mysql_stmt_close(statement);

        return false;
    }

    if (mysql_stmt_num_rows(statement) == 0) {
        lastError = "Identifiant ou mot de passe incorrect.";

        mysql_stmt_close(statement);

        return false;
    }

    unsigned long long userId = 0;

    unsigned char active = 0;

    char fullName[151] = {};

    char email[151] = {};

    char phone[31] = {};

    char passwordHash[256] = {};

    char role[32] = {};

    unsigned long lengths[5] = {};

    MYSQL_BIND results[7] = {};

    results[0].buffer_type = MYSQL_TYPE_LONGLONG;
    results[0].buffer = &userId;
    results[0].is_unsigned = 1;

    char* buffers[] = {
        fullName,
        email,
        phone,
        passwordHash,
        role
    };

    unsigned long capacities[] = {
        sizeof(fullName) - 1,
        sizeof(email) - 1,
        sizeof(phone) - 1,
        sizeof(passwordHash) - 1,
        sizeof(role) - 1
    };

    for (int i = 0; i < 5; ++i) {
        results[i + 1].buffer_type = MYSQL_TYPE_STRING;

        results[i + 1].buffer = buffers[i];

        results[i + 1].buffer_length = capacities[i];

        results[i + 1].length = &lengths[i];
    }

    results[6].buffer_type = MYSQL_TYPE_TINY;
    results[6].buffer = &active;
    results[6].is_unsigned = 1;

    if (mysql_stmt_bind_result(statement, results) != 0) {
        lastError = mysql_stmt_error(statement);

        mysql_stmt_close(statement);

        return false;
    }

    int status = mysql_stmt_fetch(statement);

    if (status != 0) {
        lastError = mysql_stmt_error(statement);

        mysql_stmt_close(statement);

        return false;
    }

    mysql_stmt_close(statement);

    if (active != 1) {
        lastError = "Ce compte est desactive.";
        return false;
    }

    if (lengths[3] >= sizeof(passwordHash)) {
        lastError = "Hash du mot de passe invalide.";
        return false;
    }

    std::string storedHash(passwordHash, lengths[3]);

    if (!verifyPassword(password, storedHash)) {
        lastError = "Identifiant ou mot de passe incorrect.";
        return false;
    }

    user.id = userId;

    user.fullName = std::string(fullName, lengths[0]);

    user.email = std::string(email, lengths[1]);

    user.phone = std::string(phone, lengths[2]);

    user.role = std::string(role, lengths[4]);

    return true;
}

// =====================================================
// RECUPERATION DES CULTURES ET DE LEURS PHOTOS
// =====================================================

bool Database::getCultivatorCrops(
    unsigned long long cultivatorId,
    std::vector<CropReport>& crops)
{
    crops.clear();

    lastError.clear();

    if (!isConnected() || cultivatorId == 0) {
        lastError = "Connexion ou identifiant cultivateur invalide.";
        return false;
    }

    const char* query =
        "SELECT id, cultivator_id, crop_name, quantity, "
        "price_per_kg, unit, location, planting_date, "
        "expected_harvest_date, harvest_date, status, "
        "description, photo, created_at "
        "FROM crop_reports "
        "WHERE cultivator_id = ? ORDER BY created_at DESC";

    MYSQL_STMT* statement = mysql_stmt_init(connection);

    if (!statement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(
            statement,
            query,
            static_cast<unsigned long>(strlen(query))) != 0) {

        lastError = mysql_stmt_error(statement);

        mysql_stmt_close(statement);

        return false;
    }

    MYSQL_BIND param = {};

    param.buffer_type = MYSQL_TYPE_LONGLONG;

    param.buffer = &cultivatorId;

    param.is_unsigned = 1;

    if (mysql_stmt_bind_param(statement, &param) != 0 ||
        mysql_stmt_execute(statement) != 0 ||
        mysql_stmt_store_result(statement) != 0) {

        lastError = mysql_stmt_error(statement);

        mysql_stmt_close(statement);

        return false;
    }

    unsigned long long id = 0;

    unsigned long long ownerId = 0;

    double quantity = 0.0;

    double pricePerKg = 0.0;

    char cropName[151] = {};

    char unit[31] = {};

    char location[256] = {};

    char plantingDate[11] = {};

    char expectedDate[11] = {};

    char harvestDate[11] = {};

    char status[32] = {};

    char description[65536] = {};

    char photo[256] = {};

    char createdAt[20] = {};

    unsigned long lengths[10] = {};

    my_bool nulls[6] = {};

    MYSQL_BIND r[14] = {};

    r[0].buffer_type = MYSQL_TYPE_LONGLONG;
    r[0].buffer = &id;
    r[0].is_unsigned = 1;

    r[1].buffer_type = MYSQL_TYPE_LONGLONG;
    r[1].buffer = &ownerId;
    r[1].is_unsigned = 1;

    r[2].buffer_type = MYSQL_TYPE_STRING;
    r[2].buffer = cropName;
    r[2].buffer_length = sizeof(cropName) - 1;
    r[2].length = &lengths[0];

    r[3].buffer_type = MYSQL_TYPE_DOUBLE;
    r[3].buffer = &quantity;

    r[4].buffer_type = MYSQL_TYPE_DOUBLE;
    r[4].buffer = &pricePerKg;
    r[4].is_null = &nulls[0];

    r[5].buffer_type = MYSQL_TYPE_STRING;
    r[5].buffer = unit;
    r[5].buffer_length = sizeof(unit) - 1;
    r[5].length = &lengths[1];

    r[6].buffer_type = MYSQL_TYPE_STRING;
    r[6].buffer = location;
    r[6].buffer_length = sizeof(location) - 1;
    r[6].length = &lengths[2];

    r[7].buffer_type = MYSQL_TYPE_STRING;
    r[7].buffer = plantingDate;
    r[7].buffer_length = sizeof(plantingDate) - 1;
    r[7].length = &lengths[3];
    r[7].is_null = &nulls[1];

    r[8].buffer_type = MYSQL_TYPE_STRING;
    r[8].buffer = expectedDate;
    r[8].buffer_length = sizeof(expectedDate) - 1;
    r[8].length = &lengths[4];
    r[8].is_null = &nulls[2];

    r[9].buffer_type = MYSQL_TYPE_STRING;
    r[9].buffer = harvestDate;
    r[9].buffer_length = sizeof(harvestDate) - 1;
    r[9].length = &lengths[5];
    r[9].is_null = &nulls[3];

    r[10].buffer_type = MYSQL_TYPE_STRING;
    r[10].buffer = status;
    r[10].buffer_length = sizeof(status) - 1;
    r[10].length = &lengths[6];

    r[11].buffer_type = MYSQL_TYPE_STRING;
    r[11].buffer = description;
    r[11].buffer_length = sizeof(description) - 1;
    r[11].length = &lengths[7];
    r[11].is_null = &nulls[4];

    r[12].buffer_type = MYSQL_TYPE_STRING;
    r[12].buffer = photo;
    r[12].buffer_length = sizeof(photo) - 1;
    r[12].length = &lengths[8];
    r[12].is_null = &nulls[5];

    r[13].buffer_type = MYSQL_TYPE_STRING;
    r[13].buffer = createdAt;
    r[13].buffer_length = sizeof(createdAt) - 1;
    r[13].length = &lengths[9];

    if (mysql_stmt_bind_result(statement, r) != 0) {
        lastError = mysql_stmt_error(statement);

        mysql_stmt_close(statement);

        return false;
    }

    int fetchStatus = 0;

    while ((fetchStatus = mysql_stmt_fetch(statement)) == 0) {
        CropReport crop{};

        crop.id = id;

        crop.cultivatorId = ownerId;

        crop.cropName = std::string(cropName, lengths[0]);

        crop.quantity = quantity;

        crop.pricePerKg = nulls[0] ? 0.0 : pricePerKg;

        crop.unit = std::string(unit, lengths[1]);

        crop.location = std::string(location, lengths[2]);

        crop.plantingDate = nulls[1]
            ? "" : std::string(plantingDate, lengths[3]);

        crop.expectedHarvestDate = nulls[2]
            ? "" : std::string(expectedDate, lengths[4]);

        crop.harvestDate = nulls[3]
            ? "" : std::string(harvestDate, lengths[5]);

        crop.status = std::string(status, lengths[6]);

        crop.description = nulls[4]
            ? "" : std::string(description, lengths[7]);

        crop.photo = nulls[5]
            ? "" : std::string(photo, lengths[8]);

        crop.createdAt = std::string(createdAt, lengths[9]);

        crops.push_back(crop);
    }

    if (fetchStatus != MYSQL_NO_DATA) {
        lastError = mysql_stmt_error(statement);

        mysql_stmt_close(statement);

        crops.clear();

        return false;
    }

    mysql_stmt_close(statement);

    // -----------------------------------------
    // RECUPERATION DES PHOTOS SUPPLEMENTAIRES
    // -----------------------------------------

    const char* photoQuery =
        "SELECT photo_path "
        "FROM crop_report_photos "
        "WHERE crop_report_id = ? "
        "ORDER BY position ASC, id ASC";

    for (CropReport& crop : crops) {
        MYSQL_STMT* photoStatement = mysql_stmt_init(connection);

        if (!photoStatement) {
            lastError = mysql_error(connection);
            crops.clear();
            return false;
        }

        if (mysql_stmt_prepare(
                photoStatement,
                photoQuery,
                static_cast<unsigned long>(strlen(photoQuery))) != 0) {

            lastError = mysql_stmt_error(photoStatement);

            mysql_stmt_close(photoStatement);

            crops.clear();

            return false;
        }

        MYSQL_BIND photoParam = {};

        photoParam.buffer_type = MYSQL_TYPE_LONGLONG;

        photoParam.buffer = &crop.id;

        photoParam.is_unsigned = 1;

        if (mysql_stmt_bind_param(photoStatement, &photoParam) != 0 ||
            mysql_stmt_execute(photoStatement) != 0 ||
            mysql_stmt_store_result(photoStatement) != 0) {

            lastError = mysql_stmt_error(photoStatement);

            mysql_stmt_close(photoStatement);

            crops.clear();

            return false;
        }

        char photoPath[256] = {};

        unsigned long photoLength = 0;

        MYSQL_BIND photoResult = {};

        photoResult.buffer_type = MYSQL_TYPE_STRING;

        photoResult.buffer = photoPath;

        photoResult.buffer_length = sizeof(photoPath) - 1;

        photoResult.length = &photoLength;

        if (mysql_stmt_bind_result(photoStatement, &photoResult) != 0) {
            lastError = mysql_stmt_error(photoStatement);

            mysql_stmt_close(photoStatement);

            crops.clear();

            return false;
        }

        int photoFetchStatus = 0;

        while ((photoFetchStatus =
                    mysql_stmt_fetch(photoStatement)) == 0) {

            if (photoLength >= sizeof(photoPath)) {
                lastError = "Un chemin de photo depasse la taille autorisee.";

                mysql_stmt_close(photoStatement);

                crops.clear();

                return false;
            }

            crop.photos.emplace_back(photoPath, photoLength);
        }

        if (photoFetchStatus != MYSQL_NO_DATA) {
            lastError = mysql_stmt_error(photoStatement);

            mysql_stmt_close(photoStatement);

            crops.clear();

            return false;
        }

        mysql_stmt_close(photoStatement);

        // Compatibilite avec les anciennes cultures
        // qui ne possedent qu'une photo principale.
        if (crop.photos.empty() && !crop.photo.empty()) {
            crop.photos.push_back(crop.photo);
        }
    }

    return true;
}

// =====================================================
// AJOUT D'UNE CULTURE
// =====================================================

bool Database::addCrop(
    const CropReport& crop,
    unsigned long long* insertedId)
{
    lastError.clear();

    if (insertedId != nullptr) {
        *insertedId = 0;
    }

    if (!isConnected()) {
        lastError = "Aucune connexion a MariaDB.";
        return false;
    }

    if (crop.cultivatorId == 0 ||
        isBlank(crop.cropName) ||
        isBlank(crop.unit) ||
        !std::isfinite(crop.quantity) ||
        crop.quantity <= 0 ||
        !std::isfinite(crop.pricePerKg) ||
        crop.pricePerKg < 0 ||
        crop.pricePerKg > 9999999999.99) {

        lastError = "Informations de culture invalides.";

        return false;
    }

    if (crop.cropName.size() > 150 ||
        crop.unit.size() > 30 ||
        crop.location.size() > 255 ||
        crop.description.size() > 65535 ||
        crop.photo.size() > 255 ||
        crop.plantingDate.size() > 10 ||
        crop.expectedHarvestDate.size() > 10) {

        lastError = "Un champ depasse la longueur maximale autorisee.";

        return false;
    }

    const char* query =
        "INSERT INTO crop_reports "
        "(cultivator_id, crop_name, quantity, price_per_kg, "
        "unit, location, planting_date, expected_harvest_date, "
        "status, description, photo) "
        "SELECT id, ?, ?, NULLIF(?, 0), ?, ?, "
        "NULLIF(?, ''), NULLIF(?, ''), "
        "'en_croissance', ?, ? FROM users "
        "WHERE id = ? AND role = 'cultivateur' AND is_active = 1";

    MYSQL_STMT* statement = mysql_stmt_init(connection);

    if (!statement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(
            statement,
            query,
            static_cast<unsigned long>(strlen(query))) != 0) {

        lastError = mysql_stmt_error(statement);

        mysql_stmt_close(statement);

        return false;
    }

    MYSQL_BIND p[10] = {};

    unsigned long long ownerId = crop.cultivatorId;

    double quantity = crop.quantity;

    double pricePerKg = crop.pricePerKg;

    const std::string* values[] = {
        &crop.cropName,
        &crop.unit,
        &crop.location,
        &crop.plantingDate,
        &crop.expectedHarvestDate,
        &crop.description,
        &crop.photo
    };

    unsigned long lengths[7] = {};

    p[0].buffer_type = MYSQL_TYPE_STRING;

    p[0].buffer = const_cast<char*>(values[0]->c_str());

    lengths[0] = values[0]->size();

    p[0].length = &lengths[0];

    p[0].buffer_length = lengths[0];

    p[1].buffer_type = MYSQL_TYPE_DOUBLE;

    p[1].buffer = &quantity;

    p[2].buffer_type = MYSQL_TYPE_DOUBLE;

    p[2].buffer = &pricePerKg;

    for (int i = 1; i < 7; ++i) {
        int index = i + 2;

        p[index].buffer_type = MYSQL_TYPE_STRING;

        p[index].buffer = const_cast<char*>(values[i]->c_str());

        lengths[i] = values[i]->size();

        p[index].length = &lengths[i];

        p[index].buffer_length = lengths[i];
    }

    p[9].buffer_type = MYSQL_TYPE_LONGLONG;

    p[9].buffer = &ownerId;

    p[9].is_unsigned = 1;

    if (mysql_stmt_bind_param(statement, p) != 0 ||
        mysql_stmt_execute(statement) != 0) {

        lastError = mysql_stmt_error(statement);

        mysql_stmt_close(statement);

        return false;
    }

    bool success = mysql_stmt_affected_rows(statement) == 1;

    if (!success) {
        lastError = "Cultivateur introuvable ou inactif.";

        mysql_stmt_close(statement);

        return false;
    }

    // -----------------------------------------
    // RECUPERATION DE L'ID DE LA CULTURE CREEE
    // -----------------------------------------

    if (insertedId != nullptr) {
        *insertedId = mysql_stmt_insert_id(statement);

        if (*insertedId == 0) {
            *insertedId = mysql_insert_id(connection);
        }

        if (*insertedId == 0) {
            lastError = "Impossible de recuperer l'identifiant de la culture.";

            mysql_stmt_close(statement);

            return false;
        }
    }

    mysql_stmt_close(statement);

    return true;
}

// =====================================================
// ENREGISTREMENT DE PLUSIEURS PHOTOS POUR UNE CULTURE
// =====================================================

bool Database::addCropPhotos(
    unsigned long long cropId,
    unsigned long long cultivatorId,
    const std::vector<std::string>& photos)
{
    lastError.clear();

    if (!isConnected() || cropId == 0 || cultivatorId == 0) {
        lastError = "Identifiants invalides.";
        return false;
    }

    if (photos.empty()) {
        return true;
    }

    if (photos.size() > 5) {
        lastError = "Une culture ne peut pas avoir plus de 5 photos.";
        return false;
    }

    for (const std::string& photo : photos) {
        if (photo.empty() || photo.size() > 255) {
            lastError = "Chemin de photo invalide.";
            return false;
        }
    }

    if (mysql_query(connection, "START TRANSACTION") != 0) {
        lastError = mysql_error(connection);
        return false;
    }

    auto rollback = [&]() {
        mysql_rollback(connection);
    };

    const char* checkQuery =
        "SELECT id FROM crop_reports "
        "WHERE id = ? AND cultivator_id = ?";

    MYSQL_STMT* checkStatement = mysql_stmt_init(connection);

    if (!checkStatement) {
        lastError = mysql_error(connection);

        rollback();

        return false;
    }

    if (mysql_stmt_prepare(
            checkStatement,
            checkQuery,
            static_cast<unsigned long>(strlen(checkQuery))) != 0) {

        lastError = mysql_stmt_error(checkStatement);

        mysql_stmt_close(checkStatement);

        rollback();

        return false;
    }

    MYSQL_BIND checkParams[2] = {};

    checkParams[0].buffer_type = MYSQL_TYPE_LONGLONG;

    checkParams[0].buffer = &cropId;

    checkParams[0].is_unsigned = 1;

    checkParams[1].buffer_type = MYSQL_TYPE_LONGLONG;

    checkParams[1].buffer = &cultivatorId;

    checkParams[1].is_unsigned = 1;

    if (mysql_stmt_bind_param(checkStatement, checkParams) != 0 ||
        mysql_stmt_execute(checkStatement) != 0 ||
        mysql_stmt_store_result(checkStatement) != 0) {

        lastError = mysql_stmt_error(checkStatement);

        mysql_stmt_close(checkStatement);

        rollback();

        return false;
    }

    bool cropExists = mysql_stmt_num_rows(checkStatement) == 1;

    mysql_stmt_close(checkStatement);

    if (!cropExists) {
        lastError = "Culture introuvable ou non autorisee.";

        rollback();

        return false;
    }

    const char* insertQuery =
        "INSERT INTO crop_report_photos "
        "(crop_report_id, photo_path, position) "
        "VALUES (?, ?, ?)";

    MYSQL_STMT* insertStatement = mysql_stmt_init(connection);

    if (!insertStatement) {
        lastError = mysql_error(connection);

        rollback();

        return false;
    }

    if (mysql_stmt_prepare(
            insertStatement,
            insertQuery,
            static_cast<unsigned long>(strlen(insertQuery))) != 0) {

        lastError = mysql_stmt_error(insertStatement);

        mysql_stmt_close(insertStatement);

        rollback();

        return false;
    }

    unsigned int position = 0;

    for (const std::string& photo : photos) {
        MYSQL_BIND params[3] = {};

        unsigned long photoLength =
            static_cast<unsigned long>(photo.size());

        params[0].buffer_type = MYSQL_TYPE_LONGLONG;

        params[0].buffer = &cropId;

        params[0].is_unsigned = 1;

        params[1].buffer_type = MYSQL_TYPE_STRING;

        params[1].buffer = const_cast<char*>(photo.c_str());

        params[1].length = &photoLength;

        params[1].buffer_length = photoLength;

        params[2].buffer_type = MYSQL_TYPE_LONG;

        params[2].buffer = &position;

        params[2].is_unsigned = 1;

        if (mysql_stmt_bind_param(insertStatement, params) != 0 ||
            mysql_stmt_execute(insertStatement) != 0) {

            lastError = mysql_stmt_error(insertStatement);

            mysql_stmt_close(insertStatement);

            rollback();

            return false;
        }

        ++position;
    }

    mysql_stmt_close(insertStatement);

    // -----------------------------------------
    // MISE A JOUR DE LA PHOTO PRINCIPALE
    // -----------------------------------------

    const char* updateQuery =
        "UPDATE crop_reports SET photo = ? "
        "WHERE id = ? AND cultivator_id = ?";

    MYSQL_STMT* updateStatement = mysql_stmt_init(connection);

    if (!updateStatement) {
        lastError = mysql_error(connection);

        rollback();

        return false;
    }

    if (mysql_stmt_prepare(
            updateStatement,
            updateQuery,
            static_cast<unsigned long>(strlen(updateQuery))) != 0) {

        lastError = mysql_stmt_error(updateStatement);

        mysql_stmt_close(updateStatement);

        rollback();

        return false;
    }

    unsigned long firstPhotoLength =
        static_cast<unsigned long>(photos[0].size());

    MYSQL_BIND updateParams[3] = {};

    updateParams[0].buffer_type = MYSQL_TYPE_STRING;

    updateParams[0].buffer = const_cast<char*>(photos[0].c_str());

    updateParams[0].length = &firstPhotoLength;

    updateParams[0].buffer_length = firstPhotoLength;

    updateParams[1].buffer_type = MYSQL_TYPE_LONGLONG;

    updateParams[1].buffer = &cropId;

    updateParams[1].is_unsigned = 1;

    updateParams[2].buffer_type = MYSQL_TYPE_LONGLONG;

    updateParams[2].buffer = &cultivatorId;

    updateParams[2].is_unsigned = 1;

    if (mysql_stmt_bind_param(updateStatement, updateParams) != 0 ||
        mysql_stmt_execute(updateStatement) != 0) {

        lastError = mysql_stmt_error(updateStatement);

        mysql_stmt_close(updateStatement);

        rollback();

        return false;
    }

    mysql_stmt_close(updateStatement);

    if (mysql_commit(connection) != 0) {
        lastError = mysql_error(connection);

        rollback();

        return false;
    }

    return true;
}

// =====================================================
// MODIFICATION D'UNE CULTURE
// =====================================================

bool Database::updateCrop(
    unsigned long long cropId,
    unsigned long long cultivatorId,
    const CropReport& crop)
{
    lastError.clear();

    if (!isConnected() ||
        cropId == 0 ||
        cultivatorId == 0 ||
        isBlank(crop.cropName) ||
        isBlank(crop.unit) ||
        !std::isfinite(crop.quantity) ||
        crop.quantity <= 0 ||
        !std::isfinite(crop.pricePerKg) ||
        crop.pricePerKg < 0 ||
        crop.pricePerKg > 9999999999.99) {

        lastError = "Informations de modification invalides.";

        return false;
    }

    if (crop.cropName.size() > 150 ||
        crop.unit.size() > 30 ||
        crop.location.size() > 255 ||
        crop.description.size() > 65535 ||
        crop.photo.size() > 255 ||
        crop.plantingDate.size() > 10 ||
        crop.expectedHarvestDate.size() > 10) {

        lastError = "Un champ depasse la longueur maximale autorisee.";

        return false;
    }

    const char* query =
        "UPDATE crop_reports SET "
        "crop_name = ?, quantity = ?, price_per_kg = NULLIF(?, 0), "
        "unit = ?, location = ?, "
        "planting_date = NULLIF(?, ''), "
        "expected_harvest_date = NULLIF(?, ''), "
        "description = ?, photo = ? "
        "WHERE id = ? AND cultivator_id = ? "
        "AND status NOT IN ('recoltee', 'annulee')";

    MYSQL_STMT* statement = mysql_stmt_init(connection);

    if (!statement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(
            statement,
            query,
            static_cast<unsigned long>(strlen(query))) != 0) {

        lastError = mysql_stmt_error(statement);

        mysql_stmt_close(statement);

        return false;
    }

    MYSQL_BIND p[11] = {};

    double quantity = crop.quantity;

    double pricePerKg = crop.pricePerKg;

    const std::string* values[] = {
        &crop.cropName,
        &crop.unit,
        &crop.location,
        &crop.plantingDate,
        &crop.expectedHarvestDate,
        &crop.description,
        &crop.photo
    };

    unsigned long lengths[7] = {};

    p[0].buffer_type = MYSQL_TYPE_STRING;

    p[0].buffer = const_cast<char*>(values[0]->c_str());

    lengths[0] = values[0]->size();

    p[0].length = &lengths[0];

    p[0].buffer_length = lengths[0];

    p[1].buffer_type = MYSQL_TYPE_DOUBLE;

    p[1].buffer = &quantity;

    p[2].buffer_type = MYSQL_TYPE_DOUBLE;

    p[2].buffer = &pricePerKg;

    for (int i = 1; i < 7; ++i) {
        int index = i + 2;

        p[index].buffer_type = MYSQL_TYPE_STRING;

        p[index].buffer = const_cast<char*>(values[i]->c_str());

        lengths[i] = values[i]->size();

        p[index].length = &lengths[i];

        p[index].buffer_length = lengths[i];
    }

    unsigned long long id = cropId;

    unsigned long long ownerId = cultivatorId;

    p[9].buffer_type = MYSQL_TYPE_LONGLONG;

    p[9].buffer = &id;

    p[9].is_unsigned = 1;

    p[10].buffer_type = MYSQL_TYPE_LONGLONG;

    p[10].buffer = &ownerId;

    p[10].is_unsigned = 1;

    if (mysql_stmt_bind_param(statement, p) != 0 ||
        mysql_stmt_execute(statement) != 0) {

        lastError = mysql_stmt_error(statement);

        mysql_stmt_close(statement);

        return false;
    }

    bool success = mysql_stmt_affected_rows(statement) > 0;

    if (!success) {
        lastError = "Culture introuvable ou non modifiable.";
    }

    mysql_stmt_close(statement);

    return success;
}

// =====================================================
// SUPPRESSION D'UNE CULTURE
// =====================================================

bool Database::deleteCrop(
    unsigned long long cropId,
    unsigned long long cultivatorId)
{
    lastError.clear();

    if (!isConnected() || cropId == 0 || cultivatorId == 0) {
        lastError = "Identifiants invalides.";
        return false;
    }

    const char* query =
        "DELETE FROM crop_reports "
        "WHERE id = ? AND cultivator_id = ? "
        "AND status <> 'recoltee'";

    MYSQL_STMT* statement = mysql_stmt_init(connection);

    if (!statement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(
            statement,
            query,
            static_cast<unsigned long>(strlen(query))) != 0) {

        lastError = mysql_stmt_error(statement);

        mysql_stmt_close(statement);

        return false;
    }

    MYSQL_BIND p[2] = {};

    unsigned long long id = cropId;

    unsigned long long ownerId = cultivatorId;

    p[0].buffer_type = MYSQL_TYPE_LONGLONG;

    p[0].buffer = &id;

    p[0].is_unsigned = 1;

    p[1].buffer_type = MYSQL_TYPE_LONGLONG;

    p[1].buffer = &ownerId;

    p[1].is_unsigned = 1;

    if (mysql_stmt_bind_param(statement, p) != 0 ||
        mysql_stmt_execute(statement) != 0) {

        lastError = mysql_stmt_error(statement);

        mysql_stmt_close(statement);

        return false;
    }

    bool success = mysql_stmt_affected_rows(statement) > 0;

    if (!success) {
        lastError = "Culture introuvable ou non supprimable.";
    }

    mysql_stmt_close(statement);

    return success;
}

// =====================================================
// SIGNALER L'ETAT D'UNE CULTURE
// =====================================================

bool Database::updateCropStatus(
    unsigned long long cropId,
    unsigned long long cultivatorId,
    const std::string& status)
{
    lastError.clear();

    if (!isConnected() || cropId == 0 || cultivatorId == 0) {
        lastError = "Identifiants invalides.";
        return false;
    }

    if (status != "presque_mure" &&
        status != "prete" &&
        status != "recoltee") {

        lastError = "Statut de culture invalide.";

        return false;
    }

    const char* query =
        "UPDATE crop_reports SET "
        "status = ?, "
        "harvest_date = CASE "
        "WHEN ? = 'recoltee' THEN COALESCE(harvest_date, CURDATE()) "
        "ELSE harvest_date END "
        "WHERE id = ? AND cultivator_id = ? "
        "AND status NOT IN ('recoltee', 'annulee')";

    MYSQL_STMT* statement = mysql_stmt_init(connection);

    if (!statement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(
            statement,
            query,
            static_cast<unsigned long>(strlen(query))) != 0) {

        lastError = mysql_stmt_error(statement);

        mysql_stmt_close(statement);

        return false;
    }

    MYSQL_BIND params[4] = {};

    unsigned long statusLength =
        static_cast<unsigned long>(status.size());

    params[0].buffer_type = MYSQL_TYPE_STRING;

    params[0].buffer = const_cast<char*>(status.c_str());

    params[0].length = &statusLength;

    params[0].buffer_length = statusLength;

    params[1].buffer_type = MYSQL_TYPE_STRING;

    params[1].buffer = const_cast<char*>(status.c_str());

    params[1].length = &statusLength;

    params[1].buffer_length = statusLength;

    unsigned long long id = cropId;

    unsigned long long ownerId = cultivatorId;

    params[2].buffer_type = MYSQL_TYPE_LONGLONG;

    params[2].buffer = &id;

    params[2].is_unsigned = 1;

    params[3].buffer_type = MYSQL_TYPE_LONGLONG;

    params[3].buffer = &ownerId;

    params[3].is_unsigned = 1;

    if (mysql_stmt_bind_param(statement, params) != 0 ||
        mysql_stmt_execute(statement) != 0) {

        lastError = mysql_stmt_error(statement);

        mysql_stmt_close(statement);

        return false;
    }

    bool success = mysql_stmt_affected_rows(statement) > 0;

    if (!success) {
        lastError =
            "Culture introuvable, deja recoltee, annulee ou statut deja identique.";
    }

    mysql_stmt_close(statement);

    return success;
}

// =====================================================
// RECUPERATION DU PROFIL DU CULTIVATEUR
// =====================================================

bool Database::getCultivatorProfile(
    unsigned long long cultivatorId,
    CultivatorProfile& profile)
{
    lastError.clear();

    profile = CultivatorProfile{};

    if (!isConnected() || cultivatorId == 0) {
        lastError = "Connexion ou identifiant cultivateur invalide.";
        return false;
    }

    const char* query =
        "SELECT "
        "u.id, "
        "u.full_name, "
        "u.email, "
        "u.phone, "
        "COALESCE(u.profile_photo, ''), "
        "COALESCE(cp.farm_name, ''), "
        "COALESCE(cp.location, ''), "
        "COALESCE(cp.description, ''), "
        "(SELECT COUNT(*) FROM crop_reports cr "
        " WHERE cr.cultivator_id = u.id), "
        "(SELECT COUNT(*) FROM crop_reports cr "
        " WHERE cr.cultivator_id = u.id "
        " AND cr.status = 'recoltee') "
        "FROM users u "
        "LEFT JOIN cultivator_profiles cp ON cp.user_id = u.id "
        "WHERE u.id = ? "
        "AND u.role = 'cultivateur' "
        "AND u.is_active = 1";

    MYSQL_STMT* statement = mysql_stmt_init(connection);

    if (!statement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(
            statement,
            query,
            static_cast<unsigned long>(strlen(query))) != 0) {

        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    MYSQL_BIND param = {};

    param.buffer_type = MYSQL_TYPE_LONGLONG;
    param.buffer = &cultivatorId;
    param.is_unsigned = 1;

    if (mysql_stmt_bind_param(statement, &param) != 0 ||
        mysql_stmt_execute(statement) != 0 ||
        mysql_stmt_store_result(statement) != 0) {

        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    if (mysql_stmt_num_rows(statement) == 0) {
        lastError = "Profil cultivateur introuvable.";
        mysql_stmt_close(statement);
        return false;
    }

    unsigned long long id = 0;
    unsigned long long totalCrops = 0;
    unsigned long long harvestedCrops = 0;

    char fullName[151] = {};
    char email[151] = {};
    char phone[31] = {};
    char profilePhoto[256] = {};
    char farmName[151] = {};
    char location[256] = {};
    char description[65536] = {};

    unsigned long lengths[7] = {};

    MYSQL_BIND results[10] = {};

    results[0].buffer_type = MYSQL_TYPE_LONGLONG;
    results[0].buffer = &id;
    results[0].is_unsigned = 1;

    char* buffers[] = {
        fullName,
        email,
        phone,
        profilePhoto,
        farmName,
        location,
        description
    };

    unsigned long capacities[] = {
        sizeof(fullName) - 1,
        sizeof(email) - 1,
        sizeof(phone) - 1,
        sizeof(profilePhoto) - 1,
        sizeof(farmName) - 1,
        sizeof(location) - 1,
        sizeof(description) - 1
    };

    for (int i = 0; i < 7; ++i) {
        results[i + 1].buffer_type = MYSQL_TYPE_STRING;
        results[i + 1].buffer = buffers[i];
        results[i + 1].buffer_length = capacities[i];
        results[i + 1].length = &lengths[i];
    }

    results[8].buffer_type = MYSQL_TYPE_LONGLONG;
    results[8].buffer = &totalCrops;
    results[8].is_unsigned = 1;

    results[9].buffer_type = MYSQL_TYPE_LONGLONG;
    results[9].buffer = &harvestedCrops;
    results[9].is_unsigned = 1;

    if (mysql_stmt_bind_result(statement, results) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    int fetchStatus = mysql_stmt_fetch(statement);

    if (fetchStatus != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    for (int i = 0; i < 7; ++i) {
        if (lengths[i] > capacities[i]) {
            lastError = "Une information du profil depasse la taille autorisee.";
            mysql_stmt_close(statement);
            return false;
        }
    }

    profile.id = id;

    profile.fullName = std::string(fullName, lengths[0]);
    profile.email = std::string(email, lengths[1]);
    profile.phone = std::string(phone, lengths[2]);
    profile.profilePhoto = std::string(profilePhoto, lengths[3]);
    profile.farmName = std::string(farmName, lengths[4]);
    profile.location = std::string(location, lengths[5]);
    profile.description = std::string(description, lengths[6]);

    profile.totalCrops = totalCrops;
    profile.harvestedCrops = harvestedCrops;

    mysql_stmt_close(statement);

    return true;
}


// =====================================================
// RECUPERATION DU TABLEAU DE BORD DU COMMERCANT
// =====================================================

bool Database::getMerchantDashboard(
    unsigned long long merchantId,
    MerchantDashboard& dashboard)
{
    lastError.clear();
    dashboard = MerchantDashboard{};

    if (!isConnected() || merchantId == 0) {
        lastError = "Connexion ou identifiant commercant invalide.";
        return false;
    }

    const char* query =
        "SELECT "
        "u.id, "
        "u.full_name, "
        "u.email, "
        "u.phone, "
        "COALESCE(u.profile_photo, ''), "
        "COALESCE(mp.business_name, ''), "
        "COALESCE(mp.business_type, ''), "
        "COALESCE(mp.location, ''), "
        "COALESCE(mp.description, ''), "
        "(SELECT COUNT(*) FROM products p "
        " WHERE p.merchant_id = u.id), "
        "(SELECT COUNT(*) FROM orders o "
        " WHERE o.merchant_id = u.id "
        " AND o.status <> 'annulee'), "
        "(SELECT COALESCE(SUM(o.total_amount), 0) "
        " FROM orders o "
        " WHERE o.merchant_id = u.id "
        " AND o.status = 'livree'), "
        "(SELECT COUNT(*) FROM reviews r "
        " WHERE r.merchant_id = u.id), "
        "(SELECT COALESCE(AVG(r.rating), 0) "
        " FROM reviews r "
        " WHERE r.merchant_id = u.id) "
        "FROM users u "
        "LEFT JOIN merchant_profiles mp ON mp.user_id = u.id "
        "WHERE u.id = ? "
        "AND u.role = 'commercant' "
        "AND u.is_active = 1";

    MYSQL_STMT* statement = mysql_stmt_init(connection);

    if (!statement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(
            statement,
            query,
            static_cast<unsigned long>(strlen(query))) != 0) {

        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    MYSQL_BIND param = {};
    param.buffer_type = MYSQL_TYPE_LONGLONG;
    param.buffer = &merchantId;
    param.is_unsigned = 1;

    if (mysql_stmt_bind_param(statement, &param) != 0 ||
        mysql_stmt_execute(statement) != 0 ||
        mysql_stmt_store_result(statement) != 0) {

        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    if (mysql_stmt_num_rows(statement) == 0) {
        lastError = "Profil commercant introuvable.";
        mysql_stmt_close(statement);
        return false;
    }

    unsigned long long id = 0;
    unsigned long long totalProducts = 0;
    unsigned long long totalOrders = 0;
    unsigned long long totalReviews = 0;

    double totalRevenue = 0.0;
    double averageRating = 0.0;

    char fullName[151] = {};
    char email[151] = {};
    char phone[31] = {};
    char profilePhoto[256] = {};
    char businessName[151] = {};
    char businessType[101] = {};
    char location[256] = {};
    char description[65536] = {};

    unsigned long lengths[8] = {};

    MYSQL_BIND results[14] = {};

    results[0].buffer_type = MYSQL_TYPE_LONGLONG;
    results[0].buffer = &id;
    results[0].is_unsigned = 1;

    char* buffers[] = {
        fullName,
        email,
        phone,
        profilePhoto,
        businessName,
        businessType,
        location,
        description
    };

    unsigned long capacities[] = {
        sizeof(fullName) - 1,
        sizeof(email) - 1,
        sizeof(phone) - 1,
        sizeof(profilePhoto) - 1,
        sizeof(businessName) - 1,
        sizeof(businessType) - 1,
        sizeof(location) - 1,
        sizeof(description) - 1
    };

    for (int i = 0; i < 8; ++i) {
        results[i + 1].buffer_type = MYSQL_TYPE_STRING;
        results[i + 1].buffer = buffers[i];
        results[i + 1].buffer_length = capacities[i];
        results[i + 1].length = &lengths[i];
    }

    results[9].buffer_type = MYSQL_TYPE_LONGLONG;
    results[9].buffer = &totalProducts;
    results[9].is_unsigned = 1;

    results[10].buffer_type = MYSQL_TYPE_LONGLONG;
    results[10].buffer = &totalOrders;
    results[10].is_unsigned = 1;

    results[11].buffer_type = MYSQL_TYPE_DOUBLE;
    results[11].buffer = &totalRevenue;

    results[12].buffer_type = MYSQL_TYPE_LONGLONG;
    results[12].buffer = &totalReviews;
    results[12].is_unsigned = 1;

    results[13].buffer_type = MYSQL_TYPE_DOUBLE;
    results[13].buffer = &averageRating;

    if (mysql_stmt_bind_result(statement, results) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    int fetchStatus = mysql_stmt_fetch(statement);

    if (fetchStatus != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    for (int i = 0; i < 8; ++i) {
        if (lengths[i] > capacities[i]) {
            lastError = "Une information du profil commercant depasse la taille autorisee.";
            mysql_stmt_close(statement);
            return false;
        }
    }

    dashboard.id = id;
    dashboard.fullName = std::string(fullName, lengths[0]);
    dashboard.email = std::string(email, lengths[1]);
    dashboard.phone = std::string(phone, lengths[2]);
    dashboard.profilePhoto = std::string(profilePhoto, lengths[3]);
    dashboard.businessName = std::string(businessName, lengths[4]);
    dashboard.businessType = std::string(businessType, lengths[5]);
    dashboard.location = std::string(location, lengths[6]);
    dashboard.description = std::string(description, lengths[7]);

    dashboard.totalProducts = totalProducts;
    dashboard.totalOrders = totalOrders;
    dashboard.totalRevenue = totalRevenue;
    dashboard.totalReviews = totalReviews;
    dashboard.averageRating = averageRating;

    mysql_stmt_close(statement);

    return true;
}




// =====================================================
// MODIFICATION DU PROFIL COMMERCANT
// =====================================================

bool Database::updateMerchantProfile(
    unsigned long long merchantId,
    const std::string& fullName,
    const std::string& email,
    const std::string& phone,
    const std::string& businessName,
    const std::string& businessType,
    const std::string& location,
    const std::string& description)
{
    lastError.clear();

    if (!isConnected() || merchantId == 0) {
        lastError = "Connexion ou identifiant commercant invalide.";
        return false;
    }

    if (isBlank(fullName) || isBlank(email) ||
        isBlank(phone) || isBlank(businessName) ||
        isBlank(businessType) || isBlank(location)) {
        lastError = "Les champs obligatoires doivent etre renseignes.";
        return false;
    }

    if (fullName.size() > 150 || email.size() > 150 ||
        phone.size() > 30 || businessName.size() > 150 ||
        businessType.size() > 30 || location.size() > 255 ||
        description.size() > 65535) {
        lastError = "Un champ depasse la longueur autorisee.";
        return false;
    }

    if (businessType != "grossiste" &&
        businessType != "detail" &&
        businessType != "revendeur" &&
        businessType != "autre") {
        lastError = "Le type d'activite selectionne est invalide.";
        return false;
    }

    std::size_t at = email.find('@');
    std::size_t dot = email.find('.', at);

    if (at == std::string::npos || at == 0 ||
        dot == std::string::npos || dot <= at + 1 ||
        dot == email.size() - 1 ||
        email.find_first_of(" \t\n\r") != std::string::npos) {
        lastError = "Adresse e-mail invalide.";
        return false;
    }

    if (mysql_query(connection, "START TRANSACTION") != 0) {
        lastError = mysql_error(connection);
        return false;
    }

    auto rollback = [&]() {
        mysql_rollback(connection);
    };

    const char* userQuery =
        "UPDATE users SET full_name = ?, email = ?, phone = ? "
        "WHERE id = ? AND role = 'commercant' AND is_active = 1";

    MYSQL_STMT* userStatement = mysql_stmt_init(connection);

    if (!userStatement) {
        lastError = mysql_error(connection);
        rollback();
        return false;
    }

    if (mysql_stmt_prepare(
            userStatement, userQuery,
            static_cast<unsigned long>(strlen(userQuery))) != 0) {
        lastError = mysql_stmt_error(userStatement);
        mysql_stmt_close(userStatement);
        rollback();
        return false;
    }

    MYSQL_BIND userParams[4] = {};
    unsigned long userLengths[3] = {};
    const std::string* userValues[] = {&fullName, &email, &phone};

    for (int i = 0; i < 3; ++i) {
        userParams[i].buffer_type = MYSQL_TYPE_STRING;
        userParams[i].buffer = const_cast<char*>(userValues[i]->c_str());
        userLengths[i] = static_cast<unsigned long>(userValues[i]->size());
        userParams[i].length = &userLengths[i];
        userParams[i].buffer_length = userLengths[i];
    }

    userParams[3].buffer_type = MYSQL_TYPE_LONGLONG;
    userParams[3].buffer = &merchantId;
    userParams[3].is_unsigned = 1;

    if (mysql_stmt_bind_param(userStatement, userParams) != 0 ||
        mysql_stmt_execute(userStatement) != 0) {
        unsigned int errorCode = mysql_stmt_errno(userStatement);
        lastError = errorCode == 1062
            ? "Cette adresse e-mail ou ce numero de telephone est deja utilise."
            : mysql_stmt_error(userStatement);
        mysql_stmt_close(userStatement);
        rollback();
        return false;
    }

    mysql_stmt_close(userStatement);

    const char* profileQuery =
        "INSERT INTO merchant_profiles "
        "(user_id, business_name, business_type, location, description) "
        "VALUES (?, ?, ?, ?, ?) "
        "ON DUPLICATE KEY UPDATE "
        "business_name = VALUES(business_name), "
        "business_type = VALUES(business_type), "
        "location = VALUES(location), "
        "description = VALUES(description)";

    MYSQL_STMT* profileStatement = mysql_stmt_init(connection);

    if (!profileStatement) {
        lastError = mysql_error(connection);
        rollback();
        return false;
    }

    if (mysql_stmt_prepare(
            profileStatement, profileQuery,
            static_cast<unsigned long>(strlen(profileQuery))) != 0) {
        lastError = mysql_stmt_error(profileStatement);
        mysql_stmt_close(profileStatement);
        rollback();
        return false;
    }

    MYSQL_BIND profileParams[5] = {};
    unsigned long profileLengths[4] = {};

    const std::string* profileValues[] = {
        &businessName, &businessType, &location, &description
    };

    profileParams[0].buffer_type = MYSQL_TYPE_LONGLONG;
    profileParams[0].buffer = &merchantId;
    profileParams[0].is_unsigned = 1;

    for (int i = 0; i < 4; ++i) {
        profileParams[i + 1].buffer_type = MYSQL_TYPE_STRING;
        profileParams[i + 1].buffer =
            const_cast<char*>(profileValues[i]->c_str());
        profileLengths[i] =
            static_cast<unsigned long>(profileValues[i]->size());
        profileParams[i + 1].length = &profileLengths[i];
        profileParams[i + 1].buffer_length = profileLengths[i];
    }

    if (mysql_stmt_bind_param(profileStatement, profileParams) != 0 ||
        mysql_stmt_execute(profileStatement) != 0) {
        lastError = mysql_stmt_error(profileStatement);
        mysql_stmt_close(profileStatement);
        rollback();
        return false;
    }

    mysql_stmt_close(profileStatement);

    if (mysql_commit(connection) != 0) {
        lastError = mysql_error(connection);
        rollback();
        return false;
    }

    return true;
}


// =====================================================
// GESTION DES VENTES DU COMMERCANT
// =====================================================

bool Database::getMerchantOrders(
    unsigned long long merchantId,
    std::vector<MerchantOrder>& orders)
{
    orders.clear();
    lastError.clear();

    if (!isConnected() || merchantId == 0) {
        lastError = "Connexion ou identifiant commercant invalide.";
        return false;
    }

    const char* query =
        "SELECT o.id, o.order_number, u.full_name, "
        "COALESCE(a.address, ''), COALESCE(a.city, ''), "
        "o.subtotal, o.delivery_fee, o.total_amount, "
        "o.status, DATE_FORMAT(o.created_at, '%Y-%m-%d %H:%i:%s') "
        "FROM orders o "
        "INNER JOIN users u ON u.id = o.client_id "
        "LEFT JOIN addresses a ON a.id = o.address_id "
        "WHERE o.merchant_id = ? "
        "AND u.is_active = 1 "
        "AND EXISTS (SELECT 1 FROM users m "
        "WHERE m.id = o.merchant_id "
        "AND m.role = 'commercant' AND m.is_active = 1) "
        "ORDER BY o.created_at DESC";

    MYSQL_STMT* statement = mysql_stmt_init(connection);

    if (!statement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(statement, query,
            static_cast<unsigned long>(strlen(query))) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    MYSQL_BIND param = {};
    param.buffer_type = MYSQL_TYPE_LONGLONG;
    param.buffer = &merchantId;
    param.is_unsigned = 1;

    if (mysql_stmt_bind_param(statement, &param) != 0 ||
        mysql_stmt_execute(statement) != 0 ||
        mysql_stmt_store_result(statement) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    unsigned long long id = 0;
    double subtotal = 0.0;
    double deliveryFee = 0.0;
    double totalAmount = 0.0;

    char orderNumber[51] = {};
    char clientName[151] = {};
    char address[2049] = {};
    char city[101] = {};
    char status[31] = {};
    char createdAt[30] = {};

    unsigned long lengths[6] = {};

    MYSQL_BIND results[10] = {};

    results[0].buffer_type = MYSQL_TYPE_LONGLONG;
    results[0].buffer = &id;
    results[0].is_unsigned = 1;

    char* buffers[] = {
        orderNumber, clientName, address, city, status, createdAt
    };

    unsigned long capacities[] = {
        sizeof(orderNumber) - 1,
        sizeof(clientName) - 1,
        sizeof(address) - 1,
        sizeof(city) - 1,
        sizeof(status) - 1,
        sizeof(createdAt) - 1
    };

    const int columns[] = {1, 2, 3, 4, 8, 9};

    for (int i = 0; i < 6; ++i) {
        results[columns[i]].buffer_type = MYSQL_TYPE_STRING;
        results[columns[i]].buffer = buffers[i];
        results[columns[i]].buffer_length = capacities[i];
        results[columns[i]].length = &lengths[i];
    }

    results[5].buffer_type = MYSQL_TYPE_DOUBLE;
    results[5].buffer = &subtotal;

    results[6].buffer_type = MYSQL_TYPE_DOUBLE;
    results[6].buffer = &deliveryFee;

    results[7].buffer_type = MYSQL_TYPE_DOUBLE;
    results[7].buffer = &totalAmount;

    if (mysql_stmt_bind_result(statement, results) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    const char* itemsQuery =
        "SELECT id, product_name, quantity, unit_price, subtotal "
        "FROM order_items WHERE order_id = ? ORDER BY id ASC";

    MYSQL_STMT* itemsStatement = mysql_stmt_init(connection);

    if (!itemsStatement ||
        mysql_stmt_prepare(itemsStatement, itemsQuery,
            static_cast<unsigned long>(strlen(itemsQuery))) != 0) {
        lastError = itemsStatement
            ? mysql_stmt_error(itemsStatement)
            : mysql_error(connection);

        if (itemsStatement) mysql_stmt_close(itemsStatement);
        mysql_stmt_close(statement);
        return false;
    }

    unsigned long long itemId = 0;
    double quantity = 0.0;
    double unitPrice = 0.0;
    double itemSubtotal = 0.0;
    char productName[151] = {};
    unsigned long productNameLength = 0;

    MYSQL_BIND itemParam = {};
    itemParam.buffer_type = MYSQL_TYPE_LONGLONG;
    itemParam.buffer = &id;
    itemParam.is_unsigned = 1;

    MYSQL_BIND itemResults[5] = {};

    itemResults[0].buffer_type = MYSQL_TYPE_LONGLONG;
    itemResults[0].buffer = &itemId;
    itemResults[0].is_unsigned = 1;

    itemResults[1].buffer_type = MYSQL_TYPE_STRING;
    itemResults[1].buffer = productName;
    itemResults[1].buffer_length = sizeof(productName) - 1;
    itemResults[1].length = &productNameLength;

    itemResults[2].buffer_type = MYSQL_TYPE_DOUBLE;
    itemResults[2].buffer = &quantity;

    itemResults[3].buffer_type = MYSQL_TYPE_DOUBLE;
    itemResults[3].buffer = &unitPrice;

    itemResults[4].buffer_type = MYSQL_TYPE_DOUBLE;
    itemResults[4].buffer = &itemSubtotal;

    if (mysql_stmt_bind_param(itemsStatement, &itemParam) != 0 ||
        mysql_stmt_bind_result(itemsStatement, itemResults) != 0) {
        lastError = mysql_stmt_error(itemsStatement);
        mysql_stmt_close(itemsStatement);
        mysql_stmt_close(statement);
        return false;
    }

    int fetchStatus = 0;

    while ((fetchStatus = mysql_stmt_fetch(statement)) == 0) {
        for (int i = 0; i < 6; ++i) {
            if (lengths[i] > capacities[i]) {
                lastError = "Une information de commande est trop longue.";
                mysql_stmt_close(itemsStatement);
                mysql_stmt_close(statement);
                return false;
            }
        }

        MerchantOrder order;
        order.id = id;
        order.orderNumber = std::string(orderNumber, lengths[0]);
        order.clientName = std::string(clientName, lengths[1]);
        order.address = std::string(address, lengths[2]);
        order.city = std::string(city, lengths[3]);
        order.subtotal = subtotal;
        order.deliveryFee = deliveryFee;
        order.totalAmount = totalAmount;
        order.status = std::string(status, lengths[4]);
        order.createdAt = std::string(createdAt, lengths[5]);

        if (mysql_stmt_execute(itemsStatement) != 0 ||
            mysql_stmt_store_result(itemsStatement) != 0) {
            lastError = mysql_stmt_error(itemsStatement);
            mysql_stmt_close(itemsStatement);
            mysql_stmt_close(statement);
            return false;
        }

        int itemFetchStatus = 0;

        while ((itemFetchStatus = mysql_stmt_fetch(itemsStatement)) == 0) {
            if (productNameLength > sizeof(productName) - 1) {
                lastError = "Nom de produit trop long.";
                mysql_stmt_close(itemsStatement);
                mysql_stmt_close(statement);
                return false;
            }

            OrderItem item;
            item.id = itemId;
            item.productName = std::string(productName, productNameLength);
            item.quantity = quantity;
            item.unitPrice = unitPrice;
            item.subtotal = itemSubtotal;

            order.items.push_back(item);
        }

        if (itemFetchStatus != MYSQL_NO_DATA) {
            lastError = mysql_stmt_error(itemsStatement);
            mysql_stmt_free_result(itemsStatement);
            mysql_stmt_close(itemsStatement);
            mysql_stmt_close(statement);
            return false;
        }

        mysql_stmt_free_result(itemsStatement);
        orders.push_back(order);
    }

    if (fetchStatus != MYSQL_NO_DATA) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(itemsStatement);
        mysql_stmt_close(statement);
        return false;
    }

    mysql_stmt_close(itemsStatement);
    mysql_stmt_close(statement);

    return true;
}


// =====================================================
// MODIFICATION DU STATUT D'UNE COMMANDE
// =====================================================

bool Database::updateMerchantOrderStatus(
    unsigned long long orderId,
    unsigned long long merchantId,
    const std::string& status)
{
    lastError.clear();

    const std::vector<std::string> allowedStatuses = {
        "en_attente",
        "confirmee",
        "en_preparation",
        "en_livraison",
        "livree",
        "annulee"
    };

    if (!isConnected() || orderId == 0 || merchantId == 0) {
        lastError = "Connexion ou identifiant invalide.";
        return false;
    }

    if (std::find(allowedStatuses.begin(), allowedStatuses.end(), status)
        == allowedStatuses.end()) {
        lastError = "Statut de commande invalide.";
        return false;
    }

    const char* query =
        "UPDATE orders o "
        "INNER JOIN users u ON u.id = o.merchant_id "
        "SET o.status = ? "
        "WHERE o.id = ? AND o.merchant_id = ? "
        "AND u.role = 'commercant' AND u.is_active = 1";

    MYSQL_STMT* statement = mysql_stmt_init(connection);

    if (!statement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(statement, query,
            static_cast<unsigned long>(strlen(query))) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    unsigned long statusLength =
        static_cast<unsigned long>(status.size());

    MYSQL_BIND params[3] = {};

    params[0].buffer_type = MYSQL_TYPE_STRING;
    params[0].buffer = const_cast<char*>(status.c_str());
    params[0].buffer_length = statusLength;
    params[0].length = &statusLength;

    params[1].buffer_type = MYSQL_TYPE_LONGLONG;
    params[1].buffer = &orderId;
    params[1].is_unsigned = 1;

    params[2].buffer_type = MYSQL_TYPE_LONGLONG;
    params[2].buffer = &merchantId;
    params[2].is_unsigned = 1;

    if (mysql_stmt_bind_param(statement, params) != 0 ||
        mysql_stmt_execute(statement) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    my_ulonglong affected = mysql_stmt_affected_rows(statement);
    mysql_stmt_close(statement);

    if (affected == 0) {
        lastError = "Commande introuvable ou statut deja identique.";
        return false;
    }

    std::string escapedStatus(status.size() * 2 + 1, '\0');
    unsigned long escapedLength = mysql_real_escape_string(
        connection, escapedStatus.data(), status.c_str(),
        static_cast<unsigned long>(status.size()));
    escapedStatus.resize(escapedLength);

    std::string notificationQuery =
        "INSERT INTO notifications "
        "(user_id,title,message,type,related_id,is_read) "
        "SELECT client_id,'Mise a jour de commande',"
        "CONCAT('Votre commande est maintenant : ','" +
        escapedStatus + "'),"
        "'order',id,0 FROM orders WHERE id=" +
        std::to_string(orderId) + " AND merchant_id=" +
        std::to_string(merchantId);

    if (mysql_query(connection, notificationQuery.c_str()) != 0) {
        lastError = mysql_error(connection);
        return false;
    }

    return true;
}


// =====================================================
// DECONNEXION
// =====================================================

void Database::disconnect()
{
    if (connection != nullptr) {
        mysql_close(connection);

        connection = nullptr;
    }
}

// =====================================================
// VERIFICATION DE LA CONNEXION
// =====================================================

bool Database::isConnected() const
{
    return connection != nullptr;
}

// =====================================================
// DERNIER MESSAGE D'ERREUR
// =====================================================

std::string Database::getError() const
{
    return lastError;
}
// =====================================================
// RECHERCHE DES UTILISATEURS POUR LA MESSAGERIE
// =====================================================

bool Database::searchMessageUsers(
    unsigned long long currentUserId,
    const std::string& search,
    std::vector<MessageUser>& users)
{
    users.clear();
    lastError.clear();

    if (!isConnected() || currentUserId == 0) {
        lastError = "Identifiant utilisateur ou connexion invalide.";
        return false;
    }

    const char* query =
        "SELECT id, full_name, role "
        "FROM users "
        "WHERE id <> ? AND is_active = 1 AND role = 'commercant' "
        "AND (full_name LIKE CONCAT('%', ?, '%') "
        "OR email LIKE CONCAT('%', ?, '%')) "
        "ORDER BY full_name ASC LIMIT 50";

    MYSQL_STMT* statement = mysql_stmt_init(connection);

    if (!statement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(
            statement, query,
            static_cast<unsigned long>(strlen(query))) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    MYSQL_BIND params[3] = {};

    unsigned long long userId = currentUserId;
    unsigned long searchLength = search.size();

    params[0].buffer_type = MYSQL_TYPE_LONGLONG;
    params[0].buffer = &userId;
    params[0].is_unsigned = 1;

    for (int i = 1; i < 3; ++i) {
        params[i].buffer_type = MYSQL_TYPE_STRING;
        params[i].buffer = const_cast<char*>(search.c_str());
        params[i].buffer_length = searchLength;
        params[i].length = &searchLength;
    }

    if (mysql_stmt_bind_param(statement, params) != 0 ||
        mysql_stmt_execute(statement) != 0 ||
        mysql_stmt_store_result(statement) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    unsigned long long id = 0;
    char fullName[151] = {};
    char role[32] = {};
    unsigned long lengths[2] = {};

    MYSQL_BIND results[3] = {};

    results[0].buffer_type = MYSQL_TYPE_LONGLONG;
    results[0].buffer = &id;
    results[0].is_unsigned = 1;

    results[1].buffer_type = MYSQL_TYPE_STRING;
    results[1].buffer = fullName;
    results[1].buffer_length = sizeof(fullName) - 1;
    results[1].length = &lengths[0];

    results[2].buffer_type = MYSQL_TYPE_STRING;
    results[2].buffer = role;
    results[2].buffer_length = sizeof(role) - 1;
    results[2].length = &lengths[1];

    if (mysql_stmt_bind_result(statement, results) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    int status;

    while ((status = mysql_stmt_fetch(statement)) == 0) {
        MessageUser user{};
        user.id = id;
        user.fullName = std::string(fullName, lengths[0]);
        user.role = std::string(role, lengths[1]);
        users.push_back(user);
    }

    if (status != MYSQL_NO_DATA) {
        lastError = mysql_stmt_error(statement);
        users.clear();
        mysql_stmt_close(statement);
        return false;
    }

    mysql_stmt_close(statement);
    return true;
}

// =====================================================
// RECUPERATION DES CONVERSATIONS
// =====================================================

bool Database::getConversations(
    unsigned long long userId,
    std::vector<Conversation>& conversations)
{
    conversations.clear();
    lastError.clear();

    if (!isConnected() || userId == 0) {
        lastError = "Identifiant utilisateur ou connexion invalide.";
        return false;
    }

    const char* query =
        "SELECT c.id, u.id, u.full_name, u.role, "
        "COALESCE(m.message, ''), "
        "COALESCE(DATE_FORMAT(m.created_at, '%Y-%m-%d %H:%i:%s'), ''), "
        "(SELECT COUNT(*) FROM messages unread "
        " WHERE unread.conversation_id = c.id "
        " AND unread.sender_id <> ? AND unread.is_read = 0) "
        "FROM conversations c "
        "JOIN users u ON u.id = "
        "CASE WHEN c.participant_one_id = ? "
        "THEN c.participant_two_id ELSE c.participant_one_id END "
        "LEFT JOIN messages m ON m.id = ("
        " SELECT m2.id FROM messages m2 "
        " WHERE m2.conversation_id = c.id "
        " ORDER BY m2.created_at DESC, m2.id DESC LIMIT 1) "
        "WHERE c.participant_one_id = ? OR c.participant_two_id = ? "
        "ORDER BY m.created_at DESC, c.updated_at DESC";

    MYSQL_STMT* statement = mysql_stmt_init(connection);

    if (!statement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(
            statement, query,
            static_cast<unsigned long>(strlen(query))) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    unsigned long long id1 = userId;
    unsigned long long id2 = userId;
    unsigned long long id3 = userId;
    unsigned long long id4 = userId;

    MYSQL_BIND params[4] = {};

    for (int i = 0; i < 4; ++i) {
        params[i].buffer_type = MYSQL_TYPE_LONGLONG;
        params[i].is_unsigned = 1;
    }

    params[0].buffer = &id1;
    params[1].buffer = &id2;
    params[2].buffer = &id3;
    params[3].buffer = &id4;

    if (mysql_stmt_bind_param(statement, params) != 0 ||
        mysql_stmt_execute(statement) != 0 ||
        mysql_stmt_store_result(statement) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    unsigned long long conversationId = 0;
    unsigned long long otherUserId = 0;
    unsigned long long unreadCount = 0;

    char fullName[151] = {};
    char role[32] = {};
    char lastMessage[5001] = {};
    char lastMessageAt[20] = {};

    unsigned long lengths[4] = {};

    MYSQL_BIND results[7] = {};

    results[0].buffer_type = MYSQL_TYPE_LONGLONG;
    results[0].buffer = &conversationId;
    results[0].is_unsigned = 1;

    results[1].buffer_type = MYSQL_TYPE_LONGLONG;
    results[1].buffer = &otherUserId;
    results[1].is_unsigned = 1;

    results[2].buffer_type = MYSQL_TYPE_STRING;
    results[2].buffer = fullName;
    results[2].buffer_length = sizeof(fullName) - 1;
    results[2].length = &lengths[0];

    results[3].buffer_type = MYSQL_TYPE_STRING;
    results[3].buffer = role;
    results[3].buffer_length = sizeof(role) - 1;
    results[3].length = &lengths[1];

    results[4].buffer_type = MYSQL_TYPE_STRING;
    results[4].buffer = lastMessage;
    results[4].buffer_length = sizeof(lastMessage) - 1;
    results[4].length = &lengths[2];

    results[5].buffer_type = MYSQL_TYPE_STRING;
    results[5].buffer = lastMessageAt;
    results[5].buffer_length = sizeof(lastMessageAt) - 1;
    results[5].length = &lengths[3];

    results[6].buffer_type = MYSQL_TYPE_LONGLONG;
    results[6].buffer = &unreadCount;
    results[6].is_unsigned = 1;

    if (mysql_stmt_bind_result(statement, results) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    int status;

    while ((status = mysql_stmt_fetch(statement)) == 0) {
        Conversation conversation{};

        conversation.id = conversationId;
        conversation.otherUserId = otherUserId;
        conversation.otherFullName =
            std::string(fullName, lengths[0]);
        conversation.otherRole =
            std::string(role, lengths[1]);
        conversation.lastMessage =
            std::string(lastMessage, lengths[2]);
        conversation.lastMessageAt =
            std::string(lastMessageAt, lengths[3]);
        conversation.unreadCount =
            static_cast<unsigned int>(unreadCount);

        conversations.push_back(conversation);
    }

    if (status != MYSQL_NO_DATA) {
        lastError = mysql_stmt_error(statement);
        conversations.clear();
        mysql_stmt_close(statement);
        return false;
    }

    mysql_stmt_close(statement);
    return true;
}

// =====================================================
// OUVERTURE OU CREATION D'UNE CONVERSATION
// =====================================================

bool Database::openConversation(
    unsigned long long userId,
    unsigned long long recipientId,
    unsigned long long& conversationId)
{
    lastError.clear();
    conversationId = 0;

    if (!isConnected() || userId == 0 ||
        recipientId == 0 || userId == recipientId) {
        lastError = "Identifiants de conversation invalides.";
        return false;
    }

    unsigned long long firstId = std::min(userId, recipientId);
    unsigned long long secondId = std::max(userId, recipientId);

    const char* query =
        "INSERT INTO conversations "
        "(participant_one_id, participant_two_id) "
        "SELECT ?, ? "
        "WHERE EXISTS (SELECT 1 FROM users "
        "WHERE id = ? AND is_active = 1) "
        "AND EXISTS (SELECT 1 FROM users "
        "WHERE id = ? AND is_active = 1) "
        "ON DUPLICATE KEY UPDATE id = LAST_INSERT_ID(id)";

    MYSQL_STMT* statement = mysql_stmt_init(connection);

    if (!statement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(
            statement, query,
            static_cast<unsigned long>(strlen(query))) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    MYSQL_BIND params[4] = {};

    unsigned long long values[4] = {
        firstId, secondId, userId, recipientId
    };

    for (int i = 0; i < 4; ++i) {
        params[i].buffer_type = MYSQL_TYPE_LONGLONG;
        params[i].buffer = &values[i];
        params[i].is_unsigned = 1;
    }

    if (mysql_stmt_bind_param(statement, params) != 0 ||
        mysql_stmt_execute(statement) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    conversationId = mysql_stmt_insert_id(statement);

    mysql_stmt_close(statement);

    if (conversationId == 0) {
        conversationId = mysql_insert_id(connection);
    }

    if (conversationId == 0) {
        lastError = "Utilisateur introuvable ou inactif.";
        return false;
    }

    return true;
}

// =====================================================
// RECUPERATION DES MESSAGES D'UNE CONVERSATION
// =====================================================

bool Database::getMessages(
    unsigned long long conversationId,
    unsigned long long userId,
    std::vector<ChatMessage>& messages)
{
    messages.clear();
    lastError.clear();

    if (!isConnected() || conversationId == 0 || userId == 0) {
        lastError = "Identifiants invalides.";
        return false;
    }

    const char* query =
        "SELECT m.id, m.sender_id, m.message, m.is_read, "
        "DATE_FORMAT(m.created_at, '%Y-%m-%d %H:%i:%s') "
        "FROM messages m "
        "JOIN conversations c ON c.id = m.conversation_id "
        "WHERE c.id = ? "
        "AND (c.participant_one_id = ? OR c.participant_two_id = ?) "
        "ORDER BY m.created_at ASC, m.id ASC";

    MYSQL_STMT* statement = mysql_stmt_init(connection);

    if (!statement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(
            statement, query,
            static_cast<unsigned long>(strlen(query))) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    unsigned long long values[3] = {
        conversationId, userId, userId
    };

    MYSQL_BIND params[3] = {};

    for (int i = 0; i < 3; ++i) {
        params[i].buffer_type = MYSQL_TYPE_LONGLONG;
        params[i].buffer = &values[i];
        params[i].is_unsigned = 1;
    }

    if (mysql_stmt_bind_param(statement, params) != 0 ||
        mysql_stmt_execute(statement) != 0 ||
        mysql_stmt_store_result(statement) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    unsigned long long id = 0;
    unsigned long long senderId = 0;
    unsigned char isRead = 0;

    char message[5001] = {};
    char createdAt[20] = {};

    unsigned long lengths[2] = {};

    MYSQL_BIND results[5] = {};

    results[0].buffer_type = MYSQL_TYPE_LONGLONG;
    results[0].buffer = &id;
    results[0].is_unsigned = 1;

    results[1].buffer_type = MYSQL_TYPE_LONGLONG;
    results[1].buffer = &senderId;
    results[1].is_unsigned = 1;

    results[2].buffer_type = MYSQL_TYPE_STRING;
    results[2].buffer = message;
    results[2].buffer_length = sizeof(message) - 1;
    results[2].length = &lengths[0];

    results[3].buffer_type = MYSQL_TYPE_TINY;
    results[3].buffer = &isRead;
    results[3].is_unsigned = 1;

    results[4].buffer_type = MYSQL_TYPE_STRING;
    results[4].buffer = createdAt;
    results[4].buffer_length = sizeof(createdAt) - 1;
    results[4].length = &lengths[1];

    if (mysql_stmt_bind_result(statement, results) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    int status;

    while ((status = mysql_stmt_fetch(statement)) == 0) {
        ChatMessage item{};

        item.id = id;
        item.senderId = senderId;
        item.message = std::string(message, lengths[0]);
        item.isRead = isRead != 0;
        item.createdAt = std::string(createdAt, lengths[1]);

        messages.push_back(item);
    }

    if (status != MYSQL_NO_DATA) {
        lastError = mysql_stmt_error(statement);
        messages.clear();
        mysql_stmt_close(statement);
        return false;
    }

    mysql_stmt_close(statement);

    // Marquer comme lus les messages reçus par cet utilisateur.
    const char* updateQuery =
        "UPDATE messages m "
        "JOIN conversations c ON c.id = m.conversation_id "
        "SET m.is_read = 1 "
        "WHERE m.conversation_id = ? "
        "AND m.sender_id <> ? "
        "AND (c.participant_one_id = ? OR c.participant_two_id = ?)";

    MYSQL_STMT* updateStatement = mysql_stmt_init(connection);

    if (!updateStatement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(
            updateStatement, updateQuery,
            static_cast<unsigned long>(strlen(updateQuery))) != 0) {
        lastError = mysql_stmt_error(updateStatement);
        mysql_stmt_close(updateStatement);
        return false;
    }

    unsigned long long updateValues[4] = {
        conversationId, userId, userId, userId
    };

    MYSQL_BIND updateParams[4] = {};

    for (int i = 0; i < 4; ++i) {
        updateParams[i].buffer_type = MYSQL_TYPE_LONGLONG;
        updateParams[i].buffer = &updateValues[i];
        updateParams[i].is_unsigned = 1;
    }

    if (mysql_stmt_bind_param(updateStatement, updateParams) != 0 ||
        mysql_stmt_execute(updateStatement) != 0) {
        lastError = mysql_stmt_error(updateStatement);
        mysql_stmt_close(updateStatement);
        return false;
    }

    mysql_stmt_close(updateStatement);
    return true;
}

// =====================================================
// ENVOI D'UN MESSAGE
// =====================================================

bool Database::sendMessage(
    unsigned long long conversationId,
    unsigned long long senderId,
    const std::string& message)
{
    lastError.clear();

    if (!isConnected() || conversationId == 0 || senderId == 0) {
        lastError = "Identifiants invalides.";
        return false;
    }

    if (isBlank(message) || message.size() > 5000) {
        lastError = "Le message est vide ou trop long.";
        return false;
    }

    const char* query =
        "INSERT INTO messages (conversation_id, sender_id, message) "
        "SELECT c.id, ?, ? FROM conversations c "
        "JOIN users u ON u.id = ? AND u.is_active = 1 "
        "WHERE c.id = ? "
        "AND (c.client_id = ? OR c.merchant_id = ?)";

    MYSQL_STMT* statement = mysql_stmt_init(connection);

    if (!statement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(
            statement, query,
            static_cast<unsigned long>(strlen(query))) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    unsigned long long conversation = conversationId;
    unsigned long long sender = senderId;
    unsigned long messageLength = message.size();

    MYSQL_BIND params[6] = {};

    params[0].buffer_type = MYSQL_TYPE_LONGLONG;
    params[0].buffer = &sender;
    params[0].is_unsigned = 1;

    params[1].buffer_type = MYSQL_TYPE_STRING;
    params[1].buffer = const_cast<char*>(message.c_str());
    params[1].buffer_length = messageLength;
    params[1].length = &messageLength;

    params[2].buffer_type = MYSQL_TYPE_LONGLONG;
    params[2].buffer = &sender;
    params[2].is_unsigned = 1;

    for (int i = 3; i < 6; ++i) {
        params[i].buffer_type = MYSQL_TYPE_LONGLONG;
        params[i].buffer = &conversation;
        params[i].is_unsigned = 1;
    }

    params[4].buffer = &sender;
    params[5].buffer = &sender;

    if (mysql_stmt_bind_param(statement, params) != 0 ||
        mysql_stmt_execute(statement) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    bool success = mysql_stmt_affected_rows(statement) == 1;

    if (!success) {
        lastError = "Conversation introuvable ou utilisateur non autorise.";
    }

    mysql_stmt_close(statement);

    if (success) {
        const char* notificationQuery =
            "INSERT INTO notifications "
            "(user_id, title, message, type, related_id, is_read) "
            "SELECT CASE WHEN c.client_id = ? THEN c.merchant_id "
            "ELSE c.client_id END, "
            "'Nouveau message', "
            "'Vous avez recu un nouveau message sur AgroMarche.', "
            "'message', c.id, 0 "
            "FROM conversations c "
            "WHERE c.id = ? AND (c.client_id = ? OR c.merchant_id = ?)";

        MYSQL_STMT* notificationStmt = mysql_stmt_init(connection);

        if (notificationStmt &&
            mysql_stmt_prepare(
                notificationStmt,
                notificationQuery,
                static_cast<unsigned long>(strlen(notificationQuery))) == 0) {

            MYSQL_BIND notificationParams[4] = {};

            notificationParams[0].buffer_type = MYSQL_TYPE_LONGLONG;
            notificationParams[0].buffer = &sender;
            notificationParams[0].is_unsigned = 1;

            notificationParams[1].buffer_type = MYSQL_TYPE_LONGLONG;
            notificationParams[1].buffer = &conversation;
            notificationParams[1].is_unsigned = 1;

            notificationParams[2].buffer_type = MYSQL_TYPE_LONGLONG;
            notificationParams[2].buffer = &sender;
            notificationParams[2].is_unsigned = 1;

            notificationParams[3].buffer_type = MYSQL_TYPE_LONGLONG;
            notificationParams[3].buffer = &sender;
            notificationParams[3].is_unsigned = 1;

            mysql_stmt_bind_param(notificationStmt, notificationParams);
            mysql_stmt_execute(notificationStmt);
        }

        if (notificationStmt) {
            mysql_stmt_close(notificationStmt);
        }
    }

    return success;
}
// =====================================================
// GESTION DES NOTIFICATIONS
// =====================================================


bool Database::createNotification(
    unsigned long long userId,
    const std::string& title,
    const std::string& message,
    const std::string& type,
    unsigned long long relatedId)
{
    lastError.clear();

    if (!isConnected() || userId == 0 ||
        title.empty() || message.empty() ||
        title.size() > 150 || message.size() > 5000 ||
        type.size() > 50) {
        lastError = "Donnees de notification invalides.";
        return false;
    }

    const char* query =
        "INSERT INTO notifications "
        "(user_id, title, message, type, related_id, is_read) "
        "VALUES (?, ?, ?, ?, ?, 0)";

    MYSQL_STMT* statement = mysql_stmt_init(connection);

    if (!statement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(
            statement, query,
            static_cast<unsigned long>(strlen(query))) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    unsigned long titleLength = title.size();
    unsigned long messageLength = message.size();
    unsigned long typeLength = type.size();

    MYSQL_BIND params[5] = {};

    params[0].buffer_type = MYSQL_TYPE_LONGLONG;
    params[0].buffer = &userId;
    params[0].is_unsigned = 1;

    params[1].buffer_type = MYSQL_TYPE_STRING;
    params[1].buffer = const_cast<char*>(title.c_str());
    params[1].buffer_length = titleLength;
    params[1].length = &titleLength;

    params[2].buffer_type = MYSQL_TYPE_STRING;
    params[2].buffer = const_cast<char*>(message.c_str());
    params[2].buffer_length = messageLength;
    params[2].length = &messageLength;

    params[3].buffer_type = MYSQL_TYPE_STRING;
    params[3].buffer = const_cast<char*>(type.c_str());
    params[3].buffer_length = typeLength;
    params[3].length = &typeLength;

    params[4].buffer_type = MYSQL_TYPE_LONGLONG;
    params[4].buffer = &relatedId;
    params[4].is_unsigned = 1;

    if (mysql_stmt_bind_param(statement, params) != 0 ||
        mysql_stmt_execute(statement) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    mysql_stmt_close(statement);
    return true;
}


bool Database::notifyActiveClientsAboutProduct(
    const std::string& productName)
{
    lastError.clear();

    if (!isConnected() || productName.empty()) {
        lastError = "Donnees de notification invalides.";
        return false;
    }

    const char* query =
        "INSERT INTO notifications "
        "(user_id, title, message, type, related_id, is_read) "
        "SELECT id, 'Nouveau produit disponible', "
        "CONCAT('Un nouveau produit : ', ?, "
        "' vient d’etre publie sur AgroMarche.'), "
        "'product', 0, 0 "
        "FROM users WHERE role = 'client' AND is_active = 1";

    MYSQL_STMT* statement = mysql_stmt_init(connection);
    if (!statement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(
            statement, query,
            static_cast<unsigned long>(strlen(query))) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    unsigned long length = productName.size();
    MYSQL_BIND param = {};
    param.buffer_type = MYSQL_TYPE_STRING;
    param.buffer = const_cast<char*>(productName.c_str());
    param.buffer_length = length;
    param.length = &length;

    if (mysql_stmt_bind_param(statement, &param) != 0 ||
        mysql_stmt_execute(statement) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    mysql_stmt_close(statement);
    return true;
}

bool Database::getNotifications(
    unsigned long long userId,
    std::vector<Notification>& notifications)
{
    notifications.clear();
    lastError.clear();

    if (!isConnected() || userId == 0) {
        lastError = "Identifiant utilisateur invalide.";
        return false;
    }

    const char* query =
        "SELECT id, user_id, title, message, "
        "COALESCE(type, ''), COALESCE(related_id, 0), "
        "COALESCE(is_read, 0), "
        "DATE_FORMAT(created_at, '%Y-%m-%d %H:%i:%s') "
        "FROM notifications "
        "WHERE user_id = ? "
        "ORDER BY created_at DESC, id DESC";

    MYSQL_STMT* statement = mysql_stmt_init(connection);

    if (!statement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(
            statement, query,
            static_cast<unsigned long>(strlen(query))) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    MYSQL_BIND params[1] = {};
    params[0].buffer_type = MYSQL_TYPE_LONGLONG;
    params[0].buffer = &userId;
    params[0].is_unsigned = 1;

    if (mysql_stmt_bind_param(statement, params) != 0 ||
        mysql_stmt_execute(statement) != 0 ||
        mysql_stmt_store_result(statement) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    unsigned long long id = 0;
    unsigned long long notificationUserId = 0;
    unsigned long long relatedId = 0;
    unsigned char isRead = 0;

    char title[151] = {};
    char message[5001] = {};
    char type[51] = {};
    char createdAt[20] = {};

    unsigned long lengths[4] = {};

    MYSQL_BIND results[8] = {};

    results[0].buffer_type = MYSQL_TYPE_LONGLONG;
    results[0].buffer = &id;
    results[0].is_unsigned = 1;

    results[1].buffer_type = MYSQL_TYPE_LONGLONG;
    results[1].buffer = &notificationUserId;
    results[1].is_unsigned = 1;

    results[2].buffer_type = MYSQL_TYPE_STRING;
    results[2].buffer = title;
    results[2].buffer_length = sizeof(title) - 1;
    results[2].length = &lengths[0];

    results[3].buffer_type = MYSQL_TYPE_STRING;
    results[3].buffer = message;
    results[3].buffer_length = sizeof(message) - 1;
    results[3].length = &lengths[1];

    results[4].buffer_type = MYSQL_TYPE_STRING;
    results[4].buffer = type;
    results[4].buffer_length = sizeof(type) - 1;
    results[4].length = &lengths[2];

    results[5].buffer_type = MYSQL_TYPE_LONGLONG;
    results[5].buffer = &relatedId;
    results[5].is_unsigned = 1;

    results[6].buffer_type = MYSQL_TYPE_TINY;
    results[6].buffer = &isRead;
    results[6].is_unsigned = 1;

    results[7].buffer_type = MYSQL_TYPE_STRING;
    results[7].buffer = createdAt;
    results[7].buffer_length = sizeof(createdAt) - 1;
    results[7].length = &lengths[3];

    if (mysql_stmt_bind_result(statement, results) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    int status;

    while ((status = mysql_stmt_fetch(statement)) == 0) {
        Notification item{};

        item.id = id;
        item.userId = notificationUserId;
        item.title = std::string(title, lengths[0]);
        item.message = std::string(message, lengths[1]);
        item.type = std::string(type, lengths[2]);
        item.relatedId = relatedId;
        item.isRead = isRead != 0;
        item.createdAt = std::string(createdAt, lengths[3]);

        notifications.push_back(item);
    }

    if (status != MYSQL_NO_DATA) {
        lastError = mysql_stmt_error(statement);
        notifications.clear();
        mysql_stmt_close(statement);
        return false;
    }

    mysql_stmt_close(statement);
    return true;
}
bool Database::getUnreadNotificationsCount(
    unsigned long long userId,
    unsigned int& count)
{
    count = 0;
    lastError.clear();

    if (!isConnected() || userId == 0) {
        lastError = "Identifiant utilisateur invalide.";
        return false;
    }

    const char* query =
        "SELECT COUNT(*) FROM notifications "
        "WHERE user_id = ? AND COALESCE(is_read, 0) = 0";

    MYSQL_STMT* statement = mysql_stmt_init(connection);

    if (!statement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(
            statement, query,
            static_cast<unsigned long>(strlen(query))) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    MYSQL_BIND params[1] = {};
    params[0].buffer_type = MYSQL_TYPE_LONGLONG;
    params[0].buffer = &userId;
    params[0].is_unsigned = 1;

    if (mysql_stmt_bind_param(statement, params) != 0 ||
        mysql_stmt_execute(statement) != 0 ||
        mysql_stmt_store_result(statement) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    unsigned long long total = 0;

    MYSQL_BIND result[1] = {};
    result[0].buffer_type = MYSQL_TYPE_LONGLONG;
    result[0].buffer = &total;
    result[0].is_unsigned = 1;

    if (mysql_stmt_bind_result(statement, result) != 0 ||
        mysql_stmt_fetch(statement) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    count = static_cast<unsigned int>(total);

    mysql_stmt_close(statement);
    return true;
}
bool Database::markNotificationAsRead(
    unsigned long long notificationId,
    unsigned long long userId)
{
    lastError.clear();

    if (!isConnected() || notificationId == 0 || userId == 0) {
        lastError = "Identifiants invalides.";
        return false;
    }

    const char* query =
        "UPDATE notifications "
        "SET is_read = 1 "
        "WHERE id = ? AND user_id = ?";

    MYSQL_STMT* statement = mysql_stmt_init(connection);

    if (!statement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(
            statement, query,
            static_cast<unsigned long>(strlen(query))) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    unsigned long long values[2] = {
        notificationId, userId
    };

    MYSQL_BIND params[2] = {};

    for (int i = 0; i < 2; ++i) {
        params[i].buffer_type = MYSQL_TYPE_LONGLONG;
        params[i].buffer = &values[i];
        params[i].is_unsigned = 1;
    }

    if (mysql_stmt_bind_param(statement, params) != 0 ||
        mysql_stmt_execute(statement) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    bool success = mysql_stmt_affected_rows(statement) == 1;

    if (!success) {
        lastError = "Notification introuvable ou utilisateur non autorise.";
    }

    mysql_stmt_close(statement);
    return success;
}


// =====================================================

bool Database::createOrdersFromCart(
    unsigned long long clientId,
    const std::string& address,
    const std::string& city,
    double deliveryFee,
    std::vector<ClientOrder>& createdOrders)
{
    createdOrders.clear();
    lastError.clear();

    if (!isConnected() || clientId == 0 ||
        !std::isfinite(deliveryFee) ||
        (deliveryFee != 0.0 && deliveryFee != 1500.0) ||
        (deliveryFee > 0 && (isBlank(address) || isBlank(city)))) {
        lastError = "Informations de commande invalides.";
        return false;
    }

    if (mysql_query(connection, "START TRANSACTION") != 0) {
        lastError = mysql_error(connection);
        return false;
    }

    auto rollback = [&]() {
        mysql_rollback(connection);
        createdOrders.clear();
    };

    std::vector<CartItem> items;
    if (!getCartItems(clientId, items) || items.empty()) {
        if (lastError.empty()) lastError = "Votre panier est vide.";
        rollback();
        return false;
    }

    auto esc = [&](const std::string& value) {
        std::string out(value.size() * 2 + 1, '\0');
        auto n = mysql_real_escape_string(
            connection, out.data(), value.c_str(),
            static_cast<unsigned long>(value.size()));
        out.resize(n);
        return out;
    };

    auto fmt = [](double value) {
        std::ostringstream out;
        out << std::fixed << std::setprecision(2) << value;
        return out.str();
    };

    std::map<unsigned long long, std::vector<CartItem>> groups;
    for (const auto& item : items) {
        if (item.quantity <= 0 || item.merchantId == 0) {
            lastError = "Article invalide dans le panier.";
            rollback();
            return false;
        }
        groups[item.merchantId].push_back(item);
    }

    unsigned long long addressId = 0;
    if (deliveryFee > 0) {
        std::string q =
            "INSERT INTO addresses(client_id,label,address,city,is_default) VALUES(" +
            std::to_string(clientId) + ",'Livraison','" + esc(address) +
            "','" + esc(city) + "',0)";
        if (mysql_query(connection, q.c_str()) != 0) {
            lastError = mysql_error(connection);
            rollback();
            return false;
        }
        addressId = mysql_insert_id(connection);
    }

    auto stamp = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();

    bool first = true;
    for (const auto& group : groups) {
        const auto merchantId = group.first;
        const auto& products = group.second;
        double subtotal = 0;
        for (const auto& item : products)
            subtotal += item.unitPrice * item.quantity;

        double fee = first ? deliveryFee : 0;
        double total = subtotal + fee;
        std::string orderNumber = "AGM" + std::to_string(stamp) +
            std::to_string(clientId) + std::to_string(merchantId);

        std::string q =
            "INSERT INTO orders(order_number,client_id,merchant_id,address_id,"
            "subtotal,delivery_fee,total_amount,status) VALUES('" +
            orderNumber + "'," + std::to_string(clientId) + "," +
            std::to_string(merchantId) + "," +
            (addressId ? std::to_string(addressId) : "NULL") + "," +
            fmt(subtotal) + "," + fmt(fee) + "," + fmt(total) +
            ",'en_attente')";

        if (mysql_query(connection, q.c_str()) != 0) {
            lastError = mysql_error(connection);
            rollback();
            return false;
        }

        unsigned long long orderId = mysql_insert_id(connection);

        for (const auto& item : products) {
            q = "UPDATE products SET quantity=quantity-" +
                fmt(item.quantity) + " WHERE id=" +
                std::to_string(item.productId) + " AND merchant_id=" +
                std::to_string(merchantId) + " AND quantity>=" +
                fmt(item.quantity) + " AND status='disponible'";

            if (mysql_query(connection, q.c_str()) != 0 ||
                mysql_affected_rows(connection) != 1) {
                lastError = "Stock insuffisant ou produit indisponible : " +
                    item.productName;
                rollback();
                return false;
            }

            q = "INSERT INTO order_items(order_id,product_id,product_name,"
                "quantity,unit_price,subtotal) VALUES(" +
                std::to_string(orderId) + "," +
                std::to_string(item.productId) + ",'" + esc(item.productName) +
                "'," + fmt(item.quantity) + "," + fmt(item.unitPrice) +
                "," + fmt(item.quantity * item.unitPrice) + ")";

            if (mysql_query(connection, q.c_str()) != 0) {
                lastError = mysql_error(connection);
                rollback();
                return false;
            }
        }

        q = "INSERT INTO payments(order_id,amount,status) VALUES(" +
            std::to_string(orderId) + "," + fmt(total) + ",'en_attente')";
        if (mysql_query(connection, q.c_str()) != 0) {
            lastError = mysql_error(connection);
            rollback();
            return false;
        }

        ClientOrder order;
        order.id = orderId;
        order.orderNumber = orderNumber;
        order.address = address;
        order.city = city;
        order.status = "en_attente";
        order.subtotal = subtotal;
        order.deliveryFee = fee;
        order.totalAmount = total;

        for (const auto& item : products) {
            ClientOrderItem oi;
            oi.productId = item.productId;
            oi.productName = item.productName;
            oi.quantity = item.quantity;
            oi.unitPrice = item.unitPrice;
            oi.subtotal = item.quantity * item.unitPrice;
            order.items.push_back(oi);
        }

        createdOrders.push_back(order);

        std::string notification =
            "Vous avez recu une nouvelle commande " + orderNumber + ".";

        std::string notificationQuery =
            "INSERT INTO notifications "
            "(user_id,title,message,type,related_id,is_read) VALUES (" +
            std::to_string(merchantId) +
            ",'Nouvelle commande','" + esc(notification) +
            "','order'," + std::to_string(orderId) + ",0)";

        if (mysql_query(connection, notificationQuery.c_str()) != 0) {
            lastError = mysql_error(connection);
            rollback();
            return false;
        }

        first = false;
    }

    std::string clear = "DELETE FROM cart_items WHERE client_id=" +
        std::to_string(clientId);
    if (mysql_query(connection, clear.c_str()) != 0) {
        lastError = mysql_error(connection);
        rollback();
        return false;
    }

    if (mysql_commit(connection) != 0) {
        lastError = mysql_error(connection);
        rollback();
        return false;
    }

    return true;
}


// GESTION DU PANIER CLIENT
// =====================================================

bool Database::getCartItems(
    unsigned long long clientId,
    std::vector<CartItem>& items)
{
    items.clear();
    lastError.clear();

    if (!isConnected() || clientId == 0) {
        lastError = "Identifiant client invalide.";
        return false;
    }

    const char* query =
        "SELECT ci.id, p.id, p.merchant_id, p.name, "
        "u.full_name, p.image, p.unit, p.selling_price, "
        "ci.quantity, p.quantity "
        "FROM cart_items ci "
        "JOIN products p ON p.id = ci.product_id "
        "JOIN users u ON u.id = p.merchant_id "
        "JOIN users c ON c.id = ci.client_id "
        "WHERE ci.client_id = ? "
        "AND c.role = 'client' AND c.is_active = 1 "
        "ORDER BY ci.created_at DESC";

    MYSQL_STMT* statement = mysql_stmt_init(connection);

    if (!statement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(statement, query,
            static_cast<unsigned long>(strlen(query))) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    MYSQL_BIND param[1] = {};
    param[0].buffer_type = MYSQL_TYPE_LONGLONG;
    param[0].buffer = &clientId;
    param[0].is_unsigned = 1;

    if (mysql_stmt_bind_param(statement, param) != 0 ||
        mysql_stmt_execute(statement) != 0 ||
        mysql_stmt_store_result(statement) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    unsigned long long ids[3] = {};
    char productName[601] = {};
    char merchantName[401] = {};
    char image[1021] = {};
    char unit[121] = {};

    unsigned long lengths[4] = {};
    my_bool nulls[4] = {};

    double numbers[3] = {};

    MYSQL_BIND result[10] = {};

    for (int i = 0; i < 3; ++i) {
        result[i].buffer_type = MYSQL_TYPE_LONGLONG;
        result[i].buffer = &ids[i];
        result[i].is_unsigned = 1;
    }

    char* buffers[] = {
        productName, merchantName, image, unit
    };

    unsigned long capacities[] = {
        sizeof(productName) - 1,
        sizeof(merchantName) - 1,
        sizeof(image) - 1,
        sizeof(unit) - 1
    };

    for (int i = 0; i < 4; ++i) {
        result[i + 3].buffer_type = MYSQL_TYPE_STRING;
        result[i + 3].buffer = buffers[i];
        result[i + 3].buffer_length = capacities[i];
        result[i + 3].length = &lengths[i];
        result[i + 3].is_null = &nulls[i];
    }

    for (int i = 0; i < 3; ++i) {
        result[i + 7].buffer_type = MYSQL_TYPE_DOUBLE;
        result[i + 7].buffer = &numbers[i];
    }

    if (mysql_stmt_bind_result(statement, result) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    int fetchStatus = 0;

    while ((fetchStatus = mysql_stmt_fetch(statement)) == 0 ||
           fetchStatus == MYSQL_DATA_TRUNCATED) {

        CartItem item{};

        item.id = ids[0];
        item.productId = ids[1];
        item.merchantId = ids[2];

        std::string* destinations[] = {
            &item.productName,
            &item.merchantName,
            &item.image,
            &item.unit
        };

        for (int i = 0; i < 4; ++i) {
            if (!nulls[i]) {
                destinations[i]->assign(
                    buffers[i],
                    std::min<unsigned long>(lengths[i], capacities[i])
                );
            }
        }

        item.unitPrice = numbers[0];
        item.quantity = numbers[1];
        item.availableStock = numbers[2];
        item.subtotal = item.unitPrice * item.quantity;

        items.push_back(item);
    }

    if (fetchStatus != MYSQL_NO_DATA) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    mysql_stmt_close(statement);
    return true;
}


bool Database::addCartItem(
    unsigned long long clientId,
    unsigned long long productId,
    double quantity)
{
    lastError.clear();

    if (!isConnected() || clientId == 0 || productId == 0 ||
        !std::isfinite(quantity) || quantity <= 0 ||
        quantity > 99999999.99) {
        lastError = "Identifiants ou quantite invalides.";
        return false;
    }

    const char* query =
        "INSERT INTO cart_items (client_id, product_id, quantity) "
        "SELECT ?, p.id, ? "
        "FROM products p "
        "JOIN users u ON u.id = ? "
        "AND u.role = 'client' AND u.is_active = 1 "
        "WHERE p.id = ? "
        "AND p.status = 'disponible' "
        "AND p.quantity >= ? "
        "AND ? <= p.quantity - COALESCE(("
        "SELECT ci.quantity FROM cart_items ci "
        "WHERE ci.client_id = ? AND ci.product_id = ?"
        "), 0) "
        "ON DUPLICATE KEY UPDATE quantity = cart_items.quantity + VALUES(quantity)";

    MYSQL_STMT* statement = mysql_stmt_init(connection);

    if (!statement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(statement, query,
            static_cast<unsigned long>(strlen(query))) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    unsigned long long ids[] = {
        clientId, clientId, productId, clientId, productId
    };

    double quantities[] = {
        quantity, quantity, quantity
    };

    MYSQL_BIND params[8] = {};

    params[0].buffer_type = MYSQL_TYPE_LONGLONG;
    params[0].buffer = &ids[0];
    params[0].is_unsigned = 1;

    params[1].buffer_type = MYSQL_TYPE_DOUBLE;
    params[1].buffer = &quantities[0];

    params[2].buffer_type = MYSQL_TYPE_LONGLONG;
    params[2].buffer = &ids[1];
    params[2].is_unsigned = 1;

    params[3].buffer_type = MYSQL_TYPE_LONGLONG;
    params[3].buffer = &ids[2];
    params[3].is_unsigned = 1;

    params[4].buffer_type = MYSQL_TYPE_DOUBLE;
    params[4].buffer = &quantities[1];

    params[5].buffer_type = MYSQL_TYPE_DOUBLE;
    params[5].buffer = &quantities[2];

    params[6].buffer_type = MYSQL_TYPE_LONGLONG;
    params[6].buffer = &ids[3];
    params[6].is_unsigned = 1;

    params[7].buffer_type = MYSQL_TYPE_LONGLONG;
    params[7].buffer = &ids[4];
    params[7].is_unsigned = 1;

    if (mysql_stmt_bind_param(statement, params) != 0 ||
        mysql_stmt_execute(statement) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    bool success = mysql_stmt_affected_rows(statement) > 0;

    if (!success) {
        lastError = "Client invalide, produit indisponible ou stock insuffisant.";
    }

    mysql_stmt_close(statement);
    return success;
}


bool Database::updateCartItem(
    unsigned long long clientId,
    unsigned long long productId,
    double quantity)
{
    lastError.clear();

    if (!isConnected() || clientId == 0 || productId == 0 ||
        !std::isfinite(quantity) || quantity <= 0 ||
        quantity > 99999999.99) {
        lastError = "Identifiants ou quantite invalides.";
        return false;
    }

    const char* query =
        "UPDATE cart_items ci "
        "JOIN products p ON p.id = ci.product_id "
        "JOIN users u ON u.id = ci.client_id "
        "SET ci.quantity = ? "
        "WHERE ci.client_id = ? "
        "AND ci.product_id = ? "
        "AND u.role = 'client' AND u.is_active = 1 "
        "AND p.status = 'disponible' "
        "AND p.quantity >= ?";

    MYSQL_STMT* statement = mysql_stmt_init(connection);

    if (!statement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(statement, query,
            static_cast<unsigned long>(strlen(query))) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    MYSQL_BIND params[4] = {};

    params[0].buffer_type = MYSQL_TYPE_DOUBLE;
    params[0].buffer = &quantity;

    params[1].buffer_type = MYSQL_TYPE_LONGLONG;
    params[1].buffer = &clientId;
    params[1].is_unsigned = 1;

    params[2].buffer_type = MYSQL_TYPE_LONGLONG;
    params[2].buffer = &productId;
    params[2].is_unsigned = 1;

    params[3].buffer_type = MYSQL_TYPE_DOUBLE;
    params[3].buffer = &quantity;

    if (mysql_stmt_bind_param(statement, params) != 0 ||
        mysql_stmt_execute(statement) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    bool success = mysql_stmt_affected_rows(statement) > 0;

    if (!success) {
        lastError = "Article introuvable, indisponible ou stock insuffisant.";
    }

    mysql_stmt_close(statement);
    return success;
}


bool Database::removeCartItem(
    unsigned long long clientId,
    unsigned long long productId)
{
    lastError.clear();

    if (!isConnected() || clientId == 0 || productId == 0) {
        lastError = "Identifiants invalides.";
        return false;
    }

    const char* query =
        "DELETE ci FROM cart_items ci "
        "JOIN users u ON u.id = ci.client_id "
        "WHERE ci.client_id = ? AND ci.product_id = ? "
        "AND u.role = 'client' AND u.is_active = 1";

    MYSQL_STMT* statement = mysql_stmt_init(connection);

    if (!statement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(statement, query,
            static_cast<unsigned long>(strlen(query))) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    MYSQL_BIND params[2] = {};

    params[0].buffer_type = MYSQL_TYPE_LONGLONG;
    params[0].buffer = &clientId;
    params[0].is_unsigned = 1;

    params[1].buffer_type = MYSQL_TYPE_LONGLONG;
    params[1].buffer = &productId;
    params[1].is_unsigned = 1;

    if (mysql_stmt_bind_param(statement, params) != 0 ||
        mysql_stmt_execute(statement) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    bool success = mysql_stmt_affected_rows(statement) == 1;

    if (!success) {
        lastError = "Article introuvable dans ce panier.";
    }

    mysql_stmt_close(statement);
    return success;
}


bool Database::clearCart(unsigned long long clientId)
{
    lastError.clear();

    if (!isConnected() || clientId == 0) {
        lastError = "Identifiant client invalide.";
        return false;
    }

    const char* query =
        "DELETE ci FROM cart_items ci "
        "JOIN users u ON u.id = ci.client_id "
        "WHERE ci.client_id = ? "
        "AND u.role = 'client' AND u.is_active = 1";

    MYSQL_STMT* statement = mysql_stmt_init(connection);

    if (!statement) {
        lastError = mysql_error(connection);
        return false;
    }

    if (mysql_stmt_prepare(statement, query,
            static_cast<unsigned long>(strlen(query))) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    MYSQL_BIND params[1] = {};

    params[0].buffer_type = MYSQL_TYPE_LONGLONG;
    params[0].buffer = &clientId;
    params[0].is_unsigned = 1;

    if (mysql_stmt_bind_param(statement, params) != 0 ||
        mysql_stmt_execute(statement) != 0) {
        lastError = mysql_stmt_error(statement);
        mysql_stmt_close(statement);
        return false;
    }

    mysql_stmt_close(statement);
    return true;
}



// =====================================================
// PROFIL CLIENT
// =====================================================

bool Database::getClientProfile(unsigned long long clientId, ClientProfile& p)
{
    lastError.clear();
    if (!isConnected() || !clientId) {
        lastError = "Identifiant client invalide.";
        return false;
    }

    std::string q =
        "SELECT u.id,u.full_name,u.email,u.phone,"
        "COALESCE(a.address,''),COALESCE(a.city,'') "
        "FROM users u LEFT JOIN addresses a "
        "ON a.client_id=u.id AND a.is_default=1 "
        "WHERE u.id=" + std::to_string(clientId) +
        " AND u.role='client' AND u.is_active=1 LIMIT 1";

    if (mysql_query(connection, q.c_str()) != 0) {
        lastError = mysql_error(connection);
        return false;
    }

    MYSQL_RES* res = mysql_store_result(connection);
    if (!res) {
        lastError = mysql_error(connection);
        return false;
    }

    MYSQL_ROW row = mysql_fetch_row(res);
    if (!row) {
        mysql_free_result(res);
        lastError = "Profil client introuvable.";
        return false;
    }

    p.id = std::strtoull(row[0] ? row[0] : "0", nullptr, 10);
    p.fullName = row[1] ? row[1] : "";
    p.email = row[2] ? row[2] : "";
    p.phone = row[3] ? row[3] : "";
    p.address = row[4] ? row[4] : "";
    p.city = row[5] ? row[5] : "";

    mysql_free_result(res);
    return true;
}

bool Database::updateClientProfile(unsigned long long clientId,
    const std::string& fullName, const std::string& email,
    const std::string& phone, const std::string& address,
    const std::string& city)
{
    lastError.clear();

    if (!isConnected() || !clientId || fullName.empty() ||
        email.empty() || phone.empty() || address.empty() || city.empty()) {
        lastError = "Veuillez remplir tous les champs.";
        return false;
    }

    if (fullName.size() > 150 || email.size() > 150 ||
        phone.size() > 30 || address.size() > 65535 || city.size() > 100) {
        lastError = "Un champ depasse la longueur autorisee.";
        return false;
    }

    auto esc = [&](const std::string& value) {
        std::string out(value.size() * 2 + 1, '\0');
        unsigned long n = mysql_real_escape_string(
            connection, out.data(), value.c_str(),
            static_cast<unsigned long>(value.size()));
        out.resize(n);
        return out;
    };

    if (mysql_query(connection, "START TRANSACTION") != 0) {
        lastError = mysql_error(connection);
        return false;
    }

    std::string q =
        "UPDATE users SET full_name='" + esc(fullName) +
        "',email='" + esc(email) + "',phone='" + esc(phone) +
        "' WHERE id=" + std::to_string(clientId) +
        " AND role='client' AND is_active=1";

    if (mysql_query(connection, q.c_str()) != 0) {
        lastError = mysql_error(connection);
        mysql_rollback(connection);
        return false;
    }

    q = "INSERT INTO addresses(client_id,label,address,city,is_default) "
        "VALUES(" + std::to_string(clientId) + ",'Livraison','" +
        esc(address) + "','" + esc(city) + "',1) "
        "ON DUPLICATE KEY UPDATE address=VALUES(address),"
        "city=VALUES(city),label='Livraison'";

    // Une seule adresse par défaut pour ce client.
    if (mysql_query(connection,
        ("UPDATE addresses SET is_default=0 WHERE client_id=" +
         std::to_string(clientId)).c_str()) != 0 ||
        mysql_query(connection, q.c_str()) != 0) {
        lastError = mysql_error(connection);
        mysql_rollback(connection);
        return false;
    }

    if (mysql_commit(connection) != 0) {
        lastError = mysql_error(connection);
        mysql_rollback(connection);
        return false;
    }
    return true;
}



// =====================================================
// EVALUATIONS DES COMMERCANTS
// =====================================================

bool Database::getReviewOrderInfo(
    unsigned long long clientId,
    unsigned long long orderId,
    ReviewOrderInfo& info)
{
    lastError.clear();

    if (!isConnected() || !clientId || !orderId) {
        lastError = "Identifiants invalides.";
        return false;
    }

    std::string query =
        "SELECT o.id, o.order_number, o.merchant_id, u.full_name, "
        "r.rating, COALESCE(r.comment, '') "
        "FROM orders o "
        "INNER JOIN users u ON u.id=o.merchant_id "
        "LEFT JOIN reviews r ON r.order_id=o.id "
        "WHERE o.id=" + std::to_string(orderId) +
        " AND o.client_id=" + std::to_string(clientId) +
        " AND o.status='livree' AND u.role='commercant'";

    if (mysql_query(connection, query.c_str()) != 0) {
        lastError = mysql_error(connection);
        return false;
    }

    MYSQL_RES* result = mysql_store_result(connection);
    if (!result) {
        lastError = mysql_error(connection);
        return false;
    }

    MYSQL_ROW row = mysql_fetch_row(result);
    if (!row) {
        mysql_free_result(result);
        lastError = "Commande introuvable, non livree ou non autorisee.";
        return false;
    }

    info.orderId = std::stoull(row[0]);
    info.orderNumber = row[1] ? row[1] : "";
    info.merchantId = std::stoull(row[2]);
    info.merchantName = row[3] ? row[3] : "";
    info.alreadyReviewed = row[4] != nullptr;
    info.rating = row[4] ? static_cast<unsigned int>(std::stoul(row[4])) : 0;
    info.comment = row[5] ? row[5] : "";

    mysql_free_result(result);
    return true;
}


bool Database::getMerchantReviews(
    unsigned long long merchantId,
    std::vector<MerchantReview>& reviews)
{
    lastError.clear();
    reviews.clear();

    if (!isConnected() || !merchantId) {
        lastError = "Identifiant commercant invalide.";
        return false;
    }

    std::string query =
        "SELECT r.id, u.full_name, r.rating, "
        "COALESCE(r.comment, ''), "
        "DATE_FORMAT(r.created_at, '%d/%m/%Y') "
        "FROM reviews r "
        "INNER JOIN users u ON u.id = r.client_id "
        "WHERE r.merchant_id = " + std::to_string(merchantId) +
        " ORDER BY r.created_at DESC";

    if (mysql_query(connection, query.c_str()) != 0) {
        lastError = mysql_error(connection);
        return false;
    }

    MYSQL_RES* result = mysql_store_result(connection);
    if (!result) {
        lastError = mysql_error(connection);
        return false;
    }

    MYSQL_ROW row;
    while ((row = mysql_fetch_row(result))) {
        MerchantReview review;
        review.id = row[0] ? std::stoull(row[0]) : 0;
        review.clientName = row[1] ? row[1] : "Client";
        review.rating = row[2] ? static_cast<unsigned int>(std::stoul(row[2])) : 0;
        review.comment = row[3] ? row[3] : "";
        review.createdAt = row[4] ? row[4] : "";
        reviews.push_back(review);
    }

    mysql_free_result(result);
    return true;
}

bool Database::createReview(
    unsigned long long clientId,
    unsigned long long orderId,
    unsigned int rating,
    const std::string& comment)
{
    lastError.clear();

    if (!isConnected() || !clientId || !orderId ||
        rating < 1 || rating > 5 || comment.size() < 5 ||
        comment.size() > 500) {
        lastError = "Note ou commentaire invalide.";
        return false;
    }

    std::string escaped(comment.size() * 2 + 1, '\0');
    unsigned long length = mysql_real_escape_string(
        connection, escaped.data(), comment.c_str(),
        static_cast<unsigned long>(comment.size()));
    escaped.resize(length);

    std::string query =
        "INSERT INTO reviews(order_id, client_id, merchant_id, rating, comment) "
        "SELECT o.id, o.client_id, o.merchant_id, " +
        std::to_string(rating) + ", '" + escaped + "' "
        "FROM orders o "
        "INNER JOIN users u ON u.id=o.merchant_id "
        "WHERE o.id=" + std::to_string(orderId) +
        " AND o.client_id=" + std::to_string(clientId) +
        " AND o.status='livree' AND u.role='commercant' "
        "AND NOT EXISTS (SELECT 1 FROM reviews r WHERE r.order_id=o.id)";

    if (mysql_query(connection, query.c_str()) != 0) {
        lastError = mysql_error(connection);
        if (lastError.find("Duplicate") != std::string::npos)
            lastError = "Cette commande a deja ete evaluee.";
        return false;
    }

    if (mysql_affected_rows(connection) != 1) {
        lastError = "Evaluation impossible : commande non livree, invalide ou deja evaluee.";
        return false;
    }

    return true;
}


// =====================================================
// HISTORIQUE DES COMMANDES CLIENT
// =====================================================
bool Database::getClientOrders(
    unsigned long long clientId,
    std::vector<ClientOrder>& orders)
{
    orders.clear();
    lastError.clear();

    if (!isConnected() || clientId == 0) {
        lastError = "Identifiant client invalide.";
        return false;
    }

    std::string query =
        "SELECT o.id,o.order_number,o.status,o.created_at,"
        "o.subtotal,o.delivery_fee,o.total_amount,"
        "COALESCE(a.address,''),COALESCE(a.city,'') "
        "FROM orders o "
        "LEFT JOIN addresses a ON a.id=o.address_id "
        "WHERE o.client_id=" + std::to_string(clientId) +
        " ORDER BY o.created_at DESC";

    if (mysql_query(connection, query.c_str()) != 0) {
        lastError = mysql_error(connection);
        return false;
    }

    MYSQL_RES* result = mysql_store_result(connection);
    if (!result) {
        lastError = mysql_error(connection);
        return false;
    }

    MYSQL_ROW row;
    while ((row = mysql_fetch_row(result))) {
        ClientOrder order;
        order.id = std::stoull(row[0] ? row[0] : "0");
        order.orderNumber = row[1] ? row[1] : "";
        order.status = row[2] ? row[2] : "";
        order.createdAt = row[3] ? row[3] : "";
        order.subtotal = row[4] ? std::stod(row[4]) : 0;
        order.deliveryFee = row[5] ? std::stod(row[5]) : 0;
        order.totalAmount = row[6] ? std::stod(row[6]) : 0;
        order.address = row[7] ? row[7] : "";
        order.city = row[8] ? row[8] : "";

        std::string itemQuery =
            "SELECT id,product_id,product_name,quantity,unit_price,subtotal "
            "FROM order_items WHERE order_id=" +
            std::to_string(order.id);

        if (mysql_query(connection, itemQuery.c_str()) != 0) {
            lastError = mysql_error(connection);
            mysql_free_result(result);
            return false;
        }

        MYSQL_RES* itemResult = mysql_store_result(connection);
        if (!itemResult) {
            lastError = mysql_error(connection);
            mysql_free_result(result);
            return false;
        }

        MYSQL_ROW itemRow;
        while ((itemRow = mysql_fetch_row(itemResult))) {
            ClientOrderItem item;
            item.id = std::stoull(itemRow[0] ? itemRow[0] : "0");
            item.productId = std::stoull(itemRow[1] ? itemRow[1] : "0");
            item.productName = itemRow[2] ? itemRow[2] : "";
            item.quantity = itemRow[3] ? std::stod(itemRow[3]) : 0;
            item.unitPrice = itemRow[4] ? std::stod(itemRow[4]) : 0;
            item.subtotal = itemRow[5] ? std::stod(itemRow[5]) : 0;
            order.items.push_back(item);
        }

        mysql_free_result(itemResult);
        orders.push_back(order);
    }

    mysql_free_result(result);
    return true;
}
