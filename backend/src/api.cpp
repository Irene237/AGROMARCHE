#include "api.h"

#include <iostream>
#include <string>
#include <vector>
#include <regex>
#include <limits>
#include <cmath>
#include <stdexcept>
#include <filesystem>
#include <fstream>
#include <chrono>
#include <atomic>
#include <algorithm>
#include <cctype>
#include <system_error>

#include <nlohmann/json.hpp>

using json = nlohmann::json;
namespace fs = std::filesystem;

// =====================================================
// CONFIGURATION DES PHOTOS
// =====================================================

static const std::size_t MAX_PHOTOS = 5;
static const std::size_t MAX_PHOTO_SIZE = 5 * 1024 * 1024;

static const fs::path UPLOAD_DIRECTORY =
    fs::current_path() / "backend" / "uploads" / "crops";

static const fs::path PRODUCT_UPLOAD_DIRECTORY =
    fs::current_path() / "backend" / "uploads" / "products";

static std::atomic<unsigned long long> photoCounter{0};

// =====================================================
// OUTILS JSON
// =====================================================

static void sendJson(
    httplib::Response& response,
    int status,
    const json& data)
{
    response.status = status;

    response.set_content(
        data.dump(),
        "application/json; charset=utf-8"
    );
}

static bool parseJson(
    const httplib::Request& request,
    json& data,
    httplib::Response& response)
{
    const std::string contentType =
        request.get_header_value("Content-Type");

    if (contentType.find("application/json") == std::string::npos) {
        sendJson(response, 415, {
            {"success", false},
            {"message", "Le format de donnees doit etre JSON."}
        });

        return false;
    }

    try {
        data = json::parse(request.body);
    }
    catch (const json::exception&) {
        sendJson(response, 400, {
            {"success", false},
            {"message", "Les donnees JSON sont invalides."}
        });

        return false;
    }

    if (!data.is_object()) {
        sendJson(response, 400, {
            {"success", false},
            {"message", "Les donnees envoyees sont invalides."}
        });

        return false;
    }

    return true;
}

// =====================================================
// LECTURE DES CHAINES JSON
// =====================================================

static bool getString(
    const json& data,
    const std::string& field,
    std::string& value,
    bool required = true)
{
    if (!data.contains(field) || data[field].is_null()) {
        if (required) {
            return false;
        }

        value.clear();
        return true;
    }

    if (!data[field].is_string()) {
        return false;
    }

    value = data[field].get<std::string>();

    if (required && value.empty()) {
        return false;
    }

    return true;
}

// =====================================================
// LECTURE DES IDENTIFIANTS
// =====================================================

static bool getUnsignedId(
    const json& data,
    const std::string& field,
    unsigned long long& value)
{
    if (!data.contains(field) ||
        !data[field].is_number_integer()) {
        return false;
    }

    try {
        long long id = data[field].get<long long>();

        if (id <= 0) {
            return false;
        }

        value = static_cast<unsigned long long>(id);
        return true;
    }
    catch (...) {
        return false;
    }
}

// =====================================================
// CONVERSION DES CATEGORIES EN JSON
// =====================================================

static std::string categoriesToJson(
    const std::vector<Category>& categories)
{
    json result = json::array();

    for (const Category& category : categories) {
        result.push_back({
            {"id", category.id},
            {"name", category.name},
            {"description", category.description}
        });
    }

    return result.dump();
}

// =====================================================
// CONVERSION DES PRODUITS EN JSON
// =====================================================

static std::string productsToJson(
    const std::vector<Product>& products)
{
    json result = json::array();

    for (const Product& product : products) {
        result.push_back({
            {"id", product.id},
            {"merchantId", product.merchantId},
            {"merchantName", product.merchantName},
            {"categoryId", product.categoryId},
            {"categoryName", product.categoryName},
            {"name", product.name},
            {"description", product.description},
            {"purchasePrice", product.purchasePrice},
            {"sellingPrice", product.sellingPrice},
            {"quantity", product.quantity},
            {"unit", product.unit},
            {"location", product.location},
            {"image", product.image},
            {"status", product.status}
        });
    }

    return result.dump();
}

// =====================================================
// CONVERSION DES CULTURES EN JSON
// =====================================================

static std::string cropsToJson(
    const std::vector<CropReport>& crops)
{
    json result = json::array();

    for (const CropReport& crop : crops) {
        result.push_back({
            {"id", crop.id},
            {"cultivatorId", crop.cultivatorId},
            {"cropName", crop.cropName},
            {"quantity", crop.quantity},
            {"pricePerKg", crop.pricePerKg},
            {"unit", crop.unit},
            {"location", crop.location},
            {"plantingDate", crop.plantingDate},
            {"expectedHarvestDate", crop.expectedHarvestDate},
            {"harvestDate", crop.harvestDate},
            {"createdAt", crop.createdAt},
            {"status", crop.status},
            {"description", crop.description},
            {"photo", crop.photo},
            {"photos", crop.photos}
        });
    }

    return result.dump();
}

// =====================================================
// LECTURE DES DONNEES D'UNE CULTURE
// =====================================================

static bool readCropData(
    const json& data,
    CropReport& crop,
    bool requireAll)
{
    if (!getString(data, "cropName", crop.cropName) ||
        !getString(data, "unit", crop.unit) ||
        !getString(data, "location", crop.location)) {
        return false;
    }

    if (!data.contains("quantity") ||
        !data["quantity"].is_number()) {
        return false;
    }

    crop.quantity = data["quantity"].get<double>();

    if (!std::isfinite(crop.quantity) ||
        crop.quantity <= 0) {
        return false;
    }

    crop.pricePerKg = 0.0;

    if (data.contains("pricePerKg") &&
        !data["pricePerKg"].is_null()) {

        if (!data["pricePerKg"].is_number()) {
            return false;
        }

        crop.pricePerKg = data["pricePerKg"].get<double>();

        if (!std::isfinite(crop.pricePerKg) ||
            crop.pricePerKg < 0 ||
            crop.pricePerKg > 9999999999.99) {
            return false;
        }
    }

    if (!getString(
            data,
            "plantingDate",
            crop.plantingDate,
            false) ||

        !getString(
            data,
            "expectedHarvestDate",
            crop.expectedHarvestDate,
            false) ||

        !getString(
            data,
            "description",
            crop.description,
            false) ||

        !getString(
            data,
            "photo",
            crop.photo,
            false)) {
        return false;
    }

    if (requireAll && crop.cropName.empty()) {
        return false;
    }

    return true;
}

// =====================================================
// GENERATION D'UN NOM DE PHOTO UNIQUE
// =====================================================

static std::string generatePhotoName(
    const std::string& extension)
{
    const auto now =
        std::chrono::steady_clock::now()
            .time_since_epoch()
            .count();

    const unsigned long long counter = ++photoCounter;

    return std::to_string(now) +
           "_" +
           std::to_string(counter) +
           extension;
}

// =====================================================
// VERIFICATION DU TYPE D'IMAGE
// =====================================================

static bool getImageExtension(
    const std::string& contentType,
    std::string& extension)
{
    if (contentType == "image/jpeg" ||
        contentType == "image/jpg") {

        extension = ".jpg";
        return true;
    }

    if (contentType == "image/png") {
        extension = ".png";
        return true;
    }

    if (contentType == "image/webp") {
        extension = ".webp";
        return true;
    }

    return false;
}

// =====================================================
// VERIFICATION DES SIGNATURES DES IMAGES
// =====================================================

static bool isValidImageContent(
    const std::string& content,
    const std::string& contentType)
{
    if (contentType == "image/jpeg" ||
        contentType == "image/jpg") {

        return content.size() >= 3 &&
               static_cast<unsigned char>(content[0]) == 0xFF &&
               static_cast<unsigned char>(content[1]) == 0xD8 &&
               static_cast<unsigned char>(content[2]) == 0xFF;
    }

    if (contentType == "image/png") {
        const unsigned char signature[] = {
            0x89, 0x50, 0x4E, 0x47,
            0x0D, 0x0A, 0x1A, 0x0A
        };

        return content.size() >= 8 &&
               std::equal(
                   signature,
                   signature + 8,
                   reinterpret_cast<const unsigned char*>(
                       content.data()
                   )
               );
    }

    if (contentType == "image/webp") {
        return content.size() >= 12 &&
               content.compare(0, 4, "RIFF") == 0 &&
               content.compare(8, 4, "WEBP") == 0;
    }

    return false;
}

// =====================================================
// LECTURE D'UN IDENTIFIANT DEPUIS UN PARAMETRE
// =====================================================

static bool parsePositiveId(
    const std::string& value,
    unsigned long long& id)
{
    try {
        std::size_t position = 0;

        unsigned long long parsed = std::stoull(
            value,
            &position
        );

        if (position != value.size() || parsed == 0) {
            return false;
        }

        id = parsed;
        return true;
    }
    catch (...) {
        return false;
    }
}

// =====================================================
// CONSTRUCTEUR
// =====================================================

Api::Api(Database& db)
    : database(db)
{
    configureRoutes();
}

// =====================================================
// DEFINITION DES ROUTES HTTP
// =====================================================

void Api::configureRoutes()
{
    // -------------------------------------------------
    // CORS
    // -------------------------------------------------

    server.set_default_headers({
        {"Access-Control-Allow-Origin", "*"},
        {"Access-Control-Allow-Methods",
         "GET, POST, PUT, DELETE, OPTIONS"},
        {"Access-Control-Allow-Headers",
         "Content-Type, Authorization"}
    });

    server.Options(
        R"(.*)",
        [](const httplib::Request&, httplib::Response& response) {
            response.status = 204;
        }
    );

    // -------------------------------------------------
    // DOSSIER DES PHOTOS
    // -------------------------------------------------

    try {
        fs::create_directories(UPLOAD_DIRECTORY);

        const fs::path uploadRoot =
            UPLOAD_DIRECTORY.parent_path();

        server.set_mount_point(
            "/uploads",
            uploadRoot.string()
        );
    }
    catch (const fs::filesystem_error& error) {
        std::cerr
            << "Erreur dossier uploads : "
            << error.what()
            << std::endl;
    }

    // -------------------------------------------------
    // VERIFICATION DE L'API
    // -------------------------------------------------

    server.Get(
        "/api/health",
        [](const httplib::Request&, httplib::Response& response) {
            sendJson(response, 200, {
                {"success", true},
                {"message", "API AGROMARCHE operationnelle"}
            });
        }
    );

    // -------------------------------------------------
    // RECUPERATION DES CATEGORIES
    // -------------------------------------------------

    server.Get(
        "/api/categories",
        [this](const httplib::Request&, httplib::Response& response) {

            std::vector<Category> categories;

            if (!database.getCategories(categories)) {
                sendJson(response, 500, {
                    {"success", false},
                    {"message",
                     "Erreur lors de la recuperation des categories."}
                });

                return;
            }

            response.set_content(
                categoriesToJson(categories),
                "application/json; charset=utf-8"
            );
        }
    );

    // -------------------------------------------------
    // RECUPERATION DES PRODUITS
    // -------------------------------------------------

    server.Get(
        "/api/products",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            unsigned long long merchantId = 0;

            if (request.has_param("merchant_id")) {
                if (!parsePositiveId(
                        request.get_param_value("merchant_id"),
                        merchantId)) {

                    sendJson(response, 400, {
                        {"success", false},
                        {"message", "Identifiant du commercant invalide."}
                    });
                    return;
                }
            }

            std::vector<Product> products;

            if (!database.getProducts(products, merchantId)) {
                sendJson(response, 500, {
                    {"success", false},
                    {"message",
                     "Erreur lors de la recuperation des produits."}
                });
                return;
            }

            response.set_content(
                productsToJson(products),
                "application/json; charset=utf-8"
            );
        }
    );

    // -------------------------------------------------
    // CONNEXION
    // -------------------------------------------------

    server.Post(
        "/api/login",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            json data;

            if (!parseJson(request, data, response)) {
                return;
            }

            std::string identifier;
            std::string password;

            if (!getString(data, "identifier", identifier) ||
                !getString(data, "password", password)) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message",
                     "Veuillez renseigner votre identifiant et votre mot de passe."}
                });

                return;
            }

            AuthenticatedUser user;

            if (!database.authenticateUser(
                    identifier,
                    password,
                    user)) {

                sendJson(response, 401, {
                    {"success", false},
                    {"message",
                     "Identifiant ou mot de passe incorrect."}
                });

                return;
            }

            if (user.role != "cultivateur" &&
                user.role != "commercant" &&
                user.role != "client") {

                sendJson(response, 403, {
                    {"success", false},
                    {"message",
                     "Le role de votre compte est invalide."}
                });

                return;
            }

            sendJson(response, 200, {
                {"success", true},
                {"message", "Connexion reussie."},
                {"user", {
                    {"id", user.id},
                    {"full_name", user.fullName},
                    {"email", user.email},
                    {"phone", user.phone},
                    {"role", user.role}
                }}
            });
        }
    );

    // -------------------------------------------------
    // INSCRIPTION D'UN CULTIVATEUR
    // -------------------------------------------------

    server.Post(
        "/api/register/cultivator",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            json data;

            if (!parseJson(request, data, response)) {
                return;
            }

            const std::vector<std::string> fields = {
                "full_name",
                "email",
                "phone",
                "password",
                "farm_name",
                "location"
            };

            for (const std::string& field : fields) {
                if (!data.contains(field) ||
                    !data[field].is_string() ||
                    data[field].get<std::string>().empty()) {

                    sendJson(response, 400, {
                        {"success", false},
                        {"message",
                         "Le champ " + field +
                         " est obligatoire ou invalide."}
                    });

                    return;
                }
            }

            if (!database.registerCultivator(
                    data["full_name"].get<std::string>(),
                    data["email"].get<std::string>(),
                    data["phone"].get<std::string>(),
                    data["password"].get<std::string>(),
                    data["farm_name"].get<std::string>(),
                    data["location"].get<std::string>())) {

                std::string error = database.getError();

                if (error.find("deja utilise") != std::string::npos) {
                    sendJson(response, 409, {
                        {"success", false},
                        {"message", error}
                    });

                    return;
                }

                sendJson(response, 400, {
                    {"success", false},
                    {"message", error}
                });

                return;
            }

            sendJson(response, 201, {
                {"success", true},
                {"message",
                 "Votre compte cultivateur a ete cree avec succes."}
            });
        }
    );


    // -------------------------------------------------
    // INSCRIPTION D'UN COMMERCANT
    // -------------------------------------------------

    server.Post(
        "/api/register/merchant",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            json data;

            if (!parseJson(request, data, response)) {
                return;
            }

            const std::vector<std::string> fields = {
                "full_name",
                "email",
                "phone",
                "password",
                "business_name",
                "business_type",
                "location"
            };

            for (const std::string& field : fields) {
                if (!data.contains(field) ||
                    !data[field].is_string() ||
                    data[field].get<std::string>().empty()) {

                    sendJson(response, 400, {
                        {"success", false},
                        {"message",
                         "Le champ " + field +
                         " est obligatoire ou invalide."}
                    });

                    return;
                }
            }

            unsigned long long userId = 0;

            if (!database.registerMerchant(
                    data["full_name"].get<std::string>(),
                    data["email"].get<std::string>(),
                    data["phone"].get<std::string>(),
                    data["password"].get<std::string>(),
                    data["business_name"].get<std::string>(),
                    data["business_type"].get<std::string>(),
                    data["location"].get<std::string>(),
                    userId)) {

                std::string error = database.getError();

                if (error.find("deja utilise") != std::string::npos) {
                    sendJson(response, 409, {
                        {"success", false},
                        {"message", error}
                    });

                    return;
                }

                sendJson(response, 400, {
                    {"success", false},
                    {"message", error}
                });

                return;
            }

            sendJson(response, 201, {
                {"success", true},
                {"message",
                 "Votre compte commercant a ete cree avec succes."},
                {"user", {
                    {"id", userId},
                    {"full_name", data["full_name"]},
                    {"email", data["email"]},
                    {"phone", data["phone"]},
                    {"role", "commercant"}
                }}
            });
        }
    );


    // -------------------------------------------------
    // INSCRIPTION D'UN CLIENT
    // -------------------------------------------------

    server.Post(
        "/api/register/client",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            json data;

            if (!parseJson(request, data, response)) {
                return;
            }

            const std::vector<std::string> fields = {
                "full_name",
                "email",
                "phone",
                "password",
                "address"
            };

            for (const std::string& field : fields) {
                if (!data.contains(field) ||
                    !data[field].is_string() ||
                    data[field].get<std::string>().empty()) {

                    sendJson(response, 400, {
                        {"success", false},
                        {"message",
                         "Le champ " + field +
                         " est obligatoire ou invalide."}
                    });

                    return;
                }
            }

            std::string city = "";

            if (data.contains("city")) {
                if (!data["city"].is_string()) {
                    sendJson(response, 400, {
                        {"success", false},
                        {"message", "Le champ city doit etre une chaine."}
                    });
                    return;
                }

                city = data["city"].get<std::string>();
            }

            unsigned long long createdUserId = 0;

            if (!database.registerClient(
                    data["full_name"].get<std::string>(),
                    data["email"].get<std::string>(),
                    data["phone"].get<std::string>(),
                    data["password"].get<std::string>(),
                    data["address"].get<std::string>(),
                    city,
                    createdUserId)) {

                std::string error = database.getError();

                if (error.find("deja utilise") != std::string::npos) {
                    sendJson(response, 409, {
                        {"success", false},
                        {"message", error}
                    });
                    return;
                }

                sendJson(response, 400, {
                    {"success", false},
                    {"message", error}
                });
                return;
            }

            sendJson(response, 201, {
                {"success", true},
                {"message", "Votre compte client a ete cree avec succes."},
                {"user", {
                    {"id", createdUserId},
                    {"full_name", data["full_name"]},
                    {"email", data["email"]},
                    {"phone", data["phone"]},
                    {"role", "client"}
                }}
            });
        }
    );

    // =================================================
    // GESTION DES CULTURES
    // =================================================

    // -------------------------------------------------
    // 1. AFFICHER LES CULTURES
    // GET /api/cultivator/crops?cultivator_id=1
    // -------------------------------------------------

    server.Get(
        "/api/cultivator/crops",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            if (!request.has_param("cultivator_id")) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message",
                     "Identifiant du cultivateur manquant."}
                });

                return;
            }

            unsigned long long cultivatorId = 0;

            if (!parsePositiveId(
                    request.get_param_value("cultivator_id"),
                    cultivatorId)) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message",
                     "Identifiant du cultivateur invalide."}
                });

                return;
            }

            std::vector<CropReport> crops;

            if (!database.getCultivatorCrops(
                    cultivatorId,
                    crops)) {

                sendJson(response, 500, {
                    {"success", false},
                    {"message",
                     "Impossible de recuperer les cultures."}
                });

                return;
            }

            sendJson(response, 200, {
                {"success", true},
                {"count", crops.size()},
                {"crops", json::parse(cropsToJson(crops))}
            });
        }
    );

    // -------------------------------------------------
    // PROFIL DU CULTIVATEUR
    // GET /api/cultivator/profile?cultivator_id=1
    // -------------------------------------------------

    server.Get(
        "/api/cultivator/profile",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            if (!request.has_param("cultivator_id")) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant du cultivateur manquant."}
                });

                return;
            }

            unsigned long long cultivatorId = 0;

            if (!parsePositiveId(
                    request.get_param_value("cultivator_id"),
                    cultivatorId)) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant du cultivateur invalide."}
                });

                return;
            }

            CultivatorProfile profile;

            if (!database.getCultivatorProfile(
                    cultivatorId,
                    profile)) {

                sendJson(response, 404, {
                    {"success", false},
                    {"message", "Profil du cultivateur introuvable."}
                });

                return;
            }

            sendJson(response, 200, {
                {"success", true},
                {"profile", {
                    {"id", profile.id},
                    {"full_name", profile.fullName},
                    {"email", profile.email},
                    {"phone", profile.phone},
                    {"profile_photo", profile.profilePhoto},
                    {"farm_name", profile.farmName},
                    {"location", profile.location},
                    {"description", profile.description},
                    {"total_crops", profile.totalCrops},
                    {"harvested_crops", profile.harvestedCrops}
                }}
            });
        }
    );


    // -------------------------------------------------
    // TABLEAU DE BORD DU COMMERCANT
    // GET /api/merchant/dashboard?merchant_id=1
    // -------------------------------------------------

    server.Get(
        "/api/merchant/dashboard",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            if (!request.has_param("merchant_id")) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant du commercant manquant."}
                });
                return;
            }

            unsigned long long merchantId = 0;

            if (!parsePositiveId(
                    request.get_param_value("merchant_id"),
                    merchantId)) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant du commercant invalide."}
                });
                return;
            }

            MerchantDashboard dashboard;

            if (!database.getMerchantDashboard(
                    merchantId,
                    dashboard)) {

                sendJson(response, 404, {
                    {"success", false},
                    {"message", "Tableau de bord du commercant introuvable."}
                });
                return;
            }

            sendJson(response, 200, {
                {"success", true},
                {"dashboard", {
                    {"id", dashboard.id},
                    {"full_name", dashboard.fullName},
                    {"email", dashboard.email},
                    {"phone", dashboard.phone},
                    {"profile_photo", dashboard.profilePhoto},
                    {"business_name", dashboard.businessName},
                    {"business_type", dashboard.businessType},
                    {"location", dashboard.location},
                    {"description", dashboard.description},
                    {"total_products", dashboard.totalProducts},
                    {"total_orders", dashboard.totalOrders},
                    {"total_revenue", dashboard.totalRevenue},
                    {"total_reviews", dashboard.totalReviews},
                    {"average_rating", dashboard.averageRating}
                }}
            });
        }
    );



    // -------------------------------------------------
    // MODIFICATION DU PROFIL COMMERCANT
    // PUT /api/merchant/profile
    // -------------------------------------------------

    server.Put(
        "/api/merchant/profile",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            json data;

            if (!parseJson(request, data, response)) {
                return;
            }

            unsigned long long merchantId = 0;
            std::string fullName;
            std::string email;
            std::string phone;
            std::string businessName;
            std::string businessType;
            std::string location;
            std::string description;

            if (!getUnsignedId(data, "merchant_id", merchantId) ||
                !getString(data, "full_name", fullName) ||
                !getString(data, "email", email) ||
                !getString(data, "phone", phone) ||
                !getString(data, "business_name", businessName) ||
                !getString(data, "business_type", businessType) ||
                !getString(data, "location", location) ||
                !getString(data, "description", description, false)) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Certains champs du profil sont manquants ou invalides."}
                });
                return;
            }

            if (!database.updateMerchantProfile(
                    merchantId,
                    fullName,
                    email,
                    phone,
                    businessName,
                    businessType,
                    location,
                    description)) {

                const std::string error = database.getError();

                const bool duplicate =
                    error.find("deja utilise") != std::string::npos;

                sendJson(response, duplicate ? 409 : 400, {
                    {"success", false},
                    {"message", error.empty()
                        ? "Impossible de modifier le profil."
                        : error}
                });
                return;
            }

            sendJson(response, 200, {
                {"success", true},
                {"message", "Profil commercant mis a jour avec succes."}
            });
        }
    );


    // -------------------------------------------------

    // -------------------------------------------------
    // PROFIL CLIENT
    // GET /api/client/profile?client_id=1
    // PUT /api/client/profile
    // -------------------------------------------------

    server.Get(
        "/api/client/profile",
        [this](const httplib::Request& request,
               httplib::Response& response) {

            if (!request.has_param("client_id")) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant du client manquant."}
                });
                return;
            }

            unsigned long long clientId = 0;
            if (!parsePositiveId(
                    request.get_param_value("client_id"), clientId)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant du client invalide."}
                });
                return;
            }

            ClientProfile profile;
            if (!database.getClientProfile(clientId, profile)) {
                sendJson(response, 404, {
                    {"success", false},
                    {"message", database.getError()}
                });
                return;
            }

            sendJson(response, 200, {
                {"success", true},
                {"profile", {
                    {"id", profile.id},
                    {"full_name", profile.fullName},
                    {"email", profile.email},
                    {"phone", profile.phone},
                    {"address", profile.address},
                    {"city", profile.city}
                }}
            });
        }
    );

    server.Put(
        "/api/client/profile",
        [this](const httplib::Request& request,
               httplib::Response& response) {

            json data;
            if (!parseJson(request, data, response)) {
                return;
            }

            unsigned long long clientId = 0;
            std::string fullName, email, phone, address, city;

            if (!getUnsignedId(data, "client_id", clientId) ||
                !getString(data, "full_name", fullName) ||
                !getString(data, "email", email) ||
                !getString(data, "phone", phone) ||
                !getString(data, "address", address, false) ||
                !getString(data, "city", city, false)) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Certains champs du profil sont invalides."}
                });
                return;
            }

            if (!database.updateClientProfile(
                    clientId, fullName, email, phone, address, city)) {

                const std::string error = database.getError();
                const bool duplicate =
                    error.find("duplicate") != std::string::npos ||
                    error.find("Duplicate") != std::string::npos ||
                    error.find("deja utilise") != std::string::npos;

                sendJson(response, duplicate ? 409 : 400, {
                    {"success", false},
                    {"message", error.empty()
                        ? "Impossible de modifier le profil."
                        : error}
                });
                return;
            }

            sendJson(response, 200, {
                {"success", true},
                {"message", "Profil client mis a jour avec succes."}
            });
        }
    );



    // HISTORIQUE DES COMMANDES CLIENT
    // GET /api/client/orders?client_id=1
    server.Get("/api/client/orders",
        [this](const httplib::Request& request,
               httplib::Response& response) {

            if (!request.has_param("client_id")) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant client manquant."}
                });
                return;
            }

            unsigned long long clientId = 0;
            if (!parsePositiveId(
                    request.get_param_value("client_id"), clientId)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant client invalide."}
                });
                return;
            }

            std::vector<ClientOrder> orders;
            if (!database.getClientOrders(clientId, orders)) {
                sendJson(response, 500, {
                    {"success", false},
                    {"message", database.getError()}
                });
                return;
            }

            json result = json::array();

            for (const auto& order : orders) {
                json items = json::array();

                for (const auto& item : order.items) {
                    items.push_back({
                        {"id", item.id},
                        {"product_id", item.productId},
                        {"product_name", item.productName},
                        {"quantity", item.quantity},
                        {"unit_price", item.unitPrice},
                        {"subtotal", item.subtotal}
                    });
                }

                result.push_back({
                    {"id", order.id},
                    {"order_number", order.orderNumber},
                    {"status", order.status},
                    {"created_at", order.createdAt},
                    {"address", order.address},
                    {"city", order.city},
                    {"subtotal", order.subtotal},
                    {"delivery_fee", order.deliveryFee},
                    {"total_amount", order.totalAmount},
                    {"items", items}
                });
            }

            sendJson(response, 200, {
                {"success", true},
                {"orders", result}
            });
        }
    );

    // COMMANDES DU COMMERCANT
    // GET /api/merchant/orders?merchant_id=1
    // -------------------------------------------------

    server.Get(
        "/api/merchant/orders",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            if (!request.has_param("merchant_id")) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant du commercant manquant."}
                });
                return;
            }

            unsigned long long merchantId = 0;

            if (!parsePositiveId(
                    request.get_param_value("merchant_id"),
                    merchantId)) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant du commercant invalide."}
                });
                return;
            }

            std::vector<MerchantOrder> orders;

            if (!database.getMerchantOrders(merchantId, orders)) {
                sendJson(response, 500, {
                    {"success", false},
                    {"message", database.getError()}
                });
                return;
            }

            json result = json::array();

            for (const auto& order : orders) {
                json items = json::array();

                for (const auto& item : order.items) {
                    items.push_back({
                        {"id", item.id},
                        {"product_name", item.productName},
                        {"quantity", item.quantity},
                        {"unit_price", item.unitPrice},
                        {"subtotal", item.subtotal}
                    });
                }

                result.push_back({
                    {"id", order.id},
                    {"order_number", order.orderNumber},
                    {"client_name", order.clientName},
                    {"address", order.address},
                    {"city", order.city},
                    {"subtotal", order.subtotal},
                    {"delivery_fee", order.deliveryFee},
                    {"total_amount", order.totalAmount},
                    {"status", order.status},
                    {"created_at", order.createdAt},
                    {"items", items}
                });
            }

            sendJson(response, 200, {
                {"success", true},
                {"orders", result}
            });
        }
    );


    // -------------------------------------------------
    // MODIFIER LE STATUT D'UNE COMMANDE
    // PUT /api/merchant/orders/:id/status
    // -------------------------------------------------

    server.Put(
        R"(/api/merchant/orders/([0-9]+)/status)",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            unsigned long long orderId = 0;

            if (!parsePositiveId(
                    request.matches[1].str(),
                    orderId)) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant de commande invalide."}
                });
                return;
            }

            json data;

            if (!parseJson(request, data, response)) {
                return;
            }

            unsigned long long merchantId = 0;
            std::string status;

            if (!getUnsignedId(data, "merchant_id", merchantId) ||
                !getString(data, "status", status)) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant du commercant ou statut invalide."}
                });
                return;
            }

            const std::vector<std::string> allowedStatuses = {
                "en_attente",
                "confirmee",
                "en_preparation",
                "en_livraison",
                "livree",
                "annulee"
            };

            if (std::find(
                    allowedStatuses.begin(),
                    allowedStatuses.end(),
                    status) == allowedStatuses.end()) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Statut de commande non autorise."}
                });
                return;
            }

            if (!database.updateMerchantOrderStatus(
                    orderId,
                    merchantId,
                    status)) {

                sendJson(response, 404, {
                    {"success", false},
                    {"message", database.getError()}
                });
                return;
            }

            sendJson(response, 200, {
                {"success", true},
                {"message", "Statut de la commande mis a jour."}
            });
        }
    );

    // -------------------------------------------------
    // 2. AJOUTER UNE CULTURE
    // POST /api/cultivator/crops
    // -------------------------------------------------


    // -------------------------------------------------
    // AJOUTER UN PRODUIT
    // POST /api/merchant/products
    // -------------------------------------------------

    server.Post(
        "/api/merchant/products",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            auto getField = [&request](const std::string& name) {
               auto range = request.files.equal_range(name);

               if (range.first != range.second) {
                   return range.first->second.content;
               }

               return request.has_param(name)
                   ? request.get_param_value(name)
                   : std::string();
           };

            auto parseId = [&getField](
                const std::string& name,
                unsigned long long& value) {

                try {
                    std::string raw = getField(name);
                    if (raw.empty()) return false;

                    std::size_t pos = 0;
                    unsigned long long parsed = std::stoull(raw, &pos);

                    if (pos != raw.size() || parsed == 0) return false;

                    value = parsed;
                    return true;
                } catch (...) {
                    return false;
                }
            };

            auto parseNumber = [&getField](
                const std::string& name,
                double& value) {

                try {
                    std::string raw = getField(name);
                    if (raw.empty()) return false;

                    std::size_t pos = 0;
                    double parsed = std::stod(raw, &pos);

                    if (pos != raw.size() || !std::isfinite(parsed))
                        return false;

                    value = parsed;
                    return true;
                } catch (...) {
                    return false;
                }
            };

            Product product{};

            if (!parseId("merchant_id", product.merchantId) ||
                !parseId("category_id", product.categoryId)) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant du commercant ou categorie invalide."}
                });
                return;
            }

            product.name = getField("name");
            product.description = getField("description");
            product.unit = getField("unit");
            product.location = getField("location");
            product.status = "disponible";

            if (!parseNumber("purchase_price", product.purchasePrice) ||
                !parseNumber("selling_price", product.sellingPrice) ||
                !parseNumber("quantity", product.quantity)) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Prix ou quantite invalide."}
                });
                return;
            }

            if (product.name.empty() ||
                product.name.size() > 150 ||
                product.unit.empty() ||
                product.unit.size() > 30 ||
                product.location.size() > 255 ||
                product.description.size() > 65535 ||
                product.purchasePrice < 0 ||
                product.sellingPrice <= product.purchasePrice ||
                product.quantity <= 0 ||
                product.purchasePrice > 9999999999.99 ||
                product.sellingPrice > 9999999999.99 ||
                product.quantity > 99999999.99) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Veuillez verifier les informations du produit."}
                });
                return;
            }

            fs::path savedPhoto;

            auto photoRange = request.files.equal_range("photo");

            if (photoRange.first != photoRange.second) {

                auto photo = photoRange.first;

                if (++photo != photoRange.second) {
                    sendJson(response, 400, {
                        {"success", false},
                        {"message", "Une seule photo est autorisee."}
                    });
                    return;
                }

                photo = photoRange.first;

                const auto& file = photo->second;

                if (file.content.size() > MAX_PHOTO_SIZE) {
                    sendJson(response, 400, {
                        {"success", false},
                        {"message", "La photo ne doit pas depasser 5 Mo."}
                    });
                    return;
                }

                std::string extension;

                if (!getImageExtension(file.content_type, extension) ||
                    !isValidImageContent(file.content, file.content_type)) {

                    sendJson(response, 400, {
                        {"success", false},
                        {"message", "Format de photo invalide. Utilisez JPG, PNG ou WEBP."}
                    });
                    return;
                }

                std::error_code ec;
                fs::create_directories(PRODUCT_UPLOAD_DIRECTORY, ec);

                if (ec) {
                    sendJson(response, 500, {
                        {"success", false},
                        {"message", "Impossible de creer le dossier des photos."}
                    });
                    return;
                }

                std::string filename = generatePhotoName(extension);
                savedPhoto = PRODUCT_UPLOAD_DIRECTORY / filename;

                std::ofstream output(savedPhoto, std::ios::binary);

                if (!output) {
                    sendJson(response, 500, {
                        {"success", false},
                        {"message", "Impossible d'enregistrer la photo."}
                    });
                    return;
                }

                output.write(
                    file.content.data(),
                    static_cast<std::streamsize>(file.content.size())
                );
                output.close();

                if (!output) {
                    fs::remove(savedPhoto, ec);

                    sendJson(response, 500, {
                        {"success", false},
                        {"message", "Erreur pendant l'enregistrement de la photo."}
                    });
                    return;
                }

                product.image = "/uploads/products/" + filename;
            }

            if (!database.addProduct(product)) {

                if (!savedPhoto.empty()) {
                    std::error_code ec;
                    fs::remove(savedPhoto, ec);
                }

                sendJson(response, 400, {
                    {"success", false},
                    {"message", database.getError()}
                });
                return;
            }

            bool notificationsSent =
                database.notifyActiveClientsAboutProduct(product.name);

            sendJson(response, 201, {
                {"success", true},
                {"notifications_sent", notificationsSent},
                {"message", "Produit ajoute avec succes."},
                {"image", product.image}
            });
        }
    );


    // -------------------------------------------------
    // MODIFIER UN PRODUIT
    // PUT /api/merchant/products/:id
    // -------------------------------------------------

    server.Put(
        R"(/api/merchant/products/([0-9]+))",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            unsigned long long productId = 0;

            if (!parsePositiveId(request.matches[1].str(), productId)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant du produit invalide."}
                });
                return;
            }

            auto getField = [&request](const std::string& name) {
                auto range = request.files.equal_range(name);

                if (range.first != range.second) {
                    return range.first->second.content;
                }

                return request.has_param(name)
                    ? request.get_param_value(name)
                    : std::string();
            };

            auto parseId = [&getField](
                const std::string& name,
                unsigned long long& value) {

                std::string raw = getField(name);

                try {
                    if (raw.empty()) return false;

                    std::size_t pos = 0;
                    unsigned long long parsed = std::stoull(raw, &pos);

                    if (pos != raw.size() || parsed == 0) return false;

                    value = parsed;
                    return true;
                }
                catch (...) {
                    return false;
                }
            };

            auto parseNumber = [&getField](
                const std::string& name,
                double& value) {

                std::string raw = getField(name);

                try {
                    if (raw.empty()) return false;

                    std::size_t pos = 0;
                    double parsed = std::stod(raw, &pos);

                    if (pos != raw.size() || !std::isfinite(parsed))
                        return false;

                    value = parsed;
                    return true;
                }
                catch (...) {
                    return false;
                }
            };

            unsigned long long merchantId = 0;

            if (!parseId("merchant_id", merchantId)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant du commercant invalide."}
                });
                return;
            }

            // Vérifier que le produit appartient au commerçant.
            std::vector<Product> products;

            if (!database.getProducts(products, merchantId)) {
                sendJson(response, 500, {
                    {"success", false},
                    {"message", database.getError()}
                });
                return;
            }

            auto existing = std::find_if(
                products.begin(),
                products.end(),
                [productId](const Product& item) {
                    return item.id == productId;
                }
            );

            if (existing == products.end()) {
                sendJson(response, 404, {
                    {"success", false},
                    {"message", "Produit introuvable ou acces non autorise."}
                });
                return;
            }

            // Partir du produit existant pour conserver sa photo.
            Product product = *existing;

            product.merchantId = merchantId;

            if (!parseId("category_id", product.categoryId)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Categorie invalide."}
                });
                return;
            }

            product.name = getField("name");
            product.description = getField("description");
            product.unit = getField("unit");
            product.location = getField("location");

            std::string newStatus = getField("status");

            if (!newStatus.empty()) {
                product.status = newStatus;
            }

            if (!parseNumber("purchase_price", product.purchasePrice) ||
                !parseNumber("selling_price", product.sellingPrice) ||
                !parseNumber("quantity", product.quantity)) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Prix ou quantite invalide."}
                });
                return;
            }

            // Gestion facultative d'une nouvelle photo.
            fs::path savedPhoto;
            auto photoRange = request.files.equal_range("photo");

            if (photoRange.first != photoRange.second) {

                auto photo = photoRange.first;

                if (++photo != photoRange.second) {
                    sendJson(response, 400, {
                        {"success", false},
                        {"message", "Une seule photo est autorisee."}
                    });
                    return;
                }

                photo = photoRange.first;
                const auto& file = photo->second;

                if (file.content.size() > MAX_PHOTO_SIZE) {
                    sendJson(response, 400, {
                        {"success", false},
                        {"message", "La photo ne doit pas depasser 5 Mo."}
                    });
                    return;
                }

                std::string extension;

                if (!getImageExtension(file.content_type, extension) ||
                    !isValidImageContent(file.content, file.content_type)) {

                    sendJson(response, 400, {
                        {"success", false},
                        {"message", "Format de photo invalide. Utilisez JPG, PNG ou WEBP."}
                    });
                    return;
                }

                std::error_code ec;
                fs::create_directories(PRODUCT_UPLOAD_DIRECTORY, ec);

                if (ec) {
                    sendJson(response, 500, {
                        {"success", false},
                        {"message", "Impossible de creer le dossier des photos."}
                    });
                    return;
                }

                std::string filename = generatePhotoName(extension);
                savedPhoto = PRODUCT_UPLOAD_DIRECTORY / filename;

                std::ofstream output(savedPhoto, std::ios::binary);

                if (!output) {
                    sendJson(response, 500, {
                        {"success", false},
                        {"message", "Impossible d'enregistrer la nouvelle photo."}
                    });
                    return;
                }

                output.write(
                    file.content.data(),
                    static_cast<std::streamsize>(file.content.size())
                );

                output.close();

                if (!output) {
                    fs::remove(savedPhoto, ec);

                    sendJson(response, 500, {
                        {"success", false},
                        {"message", "Erreur pendant l'enregistrement de la photo."}
                    });
                    return;
                }

                product.image = "/uploads/products/" + filename;
            }

            if (!database.updateProduct(productId, merchantId, product)) {

                if (!savedPhoto.empty()) {
                    std::error_code ec;
                    fs::remove(savedPhoto, ec);
                }

                sendJson(response, 400, {
                    {"success", false},
                    {"message", database.getError()}
                });
                return;
            }

            sendJson(response, 200, {
                {"success", true},
                {"message", "Produit modifie avec succes."},
                {"image", product.image}
            });
        }
    );

    server.Post(
        "/api/cultivator/crops",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            json data;

            if (!parseJson(request, data, response)) {
                return;
            }

            unsigned long long cultivatorId = 0;

            if (!getUnsignedId(
                    data,
                    "cultivatorId",
                    cultivatorId)) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message",
                     "Identifiant du cultivateur invalide."}
                });

                return;
            }

            CropReport crop{};

            crop.cultivatorId = cultivatorId;

            if (!readCropData(data, crop, true)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message",
                     "Les informations de la culture sont incompletes ou invalides."}
                });

                return;
            }

            unsigned long long newCropId = 0;

            if (!database.addCrop(crop, &newCropId)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", database.getError()}
                });

                return;
            }

            sendJson(response, 201, {
                {"success", true},
                {"message", "Culture ajoutee avec succes."},
                {"cropId", newCropId}
            });
        }
    );

    // -------------------------------------------------
    // 3. AJOUTER LES PHOTOS D'UNE CULTURE
    //
    // POST /api/cultivator/crops/:id/photos?cultivator_id=2
    //
    // FormData :
    // photos : maximum 5 fichiers
    // -------------------------------------------------

    server.Post(
        R"(/api/cultivator/crops/([0-9]+)/photos)",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            // Recuperation de l'identifiant de la culture.

            unsigned long long cropId = 0;

            if (!parsePositiveId(
                    request.matches[1].str(),
                    cropId)) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant de culture invalide."}
                });

                return;
            }

            // Verification du format multipart.

            if (!request.is_multipart_form_data()) {
                sendJson(response, 415, {
                    {"success", false},
                    {"message",
                     "Les photos doivent etre envoyees en multipart/form-data."}
                });

                return;
            }

            // CORRECTION :
            // L'identifiant du cultivateur est maintenant lu
            // depuis les parametres de l'URL.

            if (!request.has_param("cultivator_id")) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message",
                     "Identifiant du cultivateur manquant dans l'URL."}
                });

                return;
            }

            unsigned long long cultivatorId = 0;

            if (!parsePositiveId(
                    request.get_param_value("cultivator_id"),
                    cultivatorId)) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message",
                     "Identifiant du cultivateur invalide."}
                });

                return;
            }

            // Recuperation des photos.

            auto selectedRange = request.files.equal_range("photos");

            std::size_t photoCount = 0;

            for (auto it = selectedRange.first;
                 it != selectedRange.second;
                 ++it) {
                ++photoCount;
            }

            // Accepter aussi le champ photo au singulier.

            if (photoCount == 0) {
                selectedRange = request.files.equal_range("photo");

                for (auto it = selectedRange.first;
                     it != selectedRange.second;
                     ++it) {
                    ++photoCount;
                }
            }

            if (photoCount == 0) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Aucune photo n'a ete envoyee."}
                });

                return;
            }

            if (photoCount > MAX_PHOTOS) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message",
                     "Vous ne pouvez pas envoyer plus de 5 photos."}
                });

                return;
            }

            std::vector<std::string> savedPhotos;
            std::vector<fs::path> createdFiles;

            try {
                fs::create_directories(UPLOAD_DIRECTORY);

                selectedRange = request.files.count("photos") > 0
                    ? request.files.equal_range("photos")
                    : request.files.equal_range("photo");

                for (auto it = selectedRange.first;
                     it != selectedRange.second;
                     ++it) {

                    const httplib::MultipartFormData& file = it->second;

                    if (file.content.empty() ||
                        file.content.size() > MAX_PHOTO_SIZE) {

                        throw std::runtime_error(
                            "Une photo est vide ou depasse 5 Mo."
                        );
                    }

                    std::string extension;

                    if (!getImageExtension(
                            file.content_type,
                            extension)) {

                        throw std::runtime_error(
                            "Format de photo non autorise. Utilisez JPG, PNG ou WEBP."
                        );
                    }

                    if (!isValidImageContent(
                            file.content,
                            file.content_type)) {

                        throw std::runtime_error(
                            "Le contenu d'une image est invalide."
                        );
                    }

                    const std::string filename =
                        generatePhotoName(extension);

                    const fs::path fullPath =
                        UPLOAD_DIRECTORY / filename;

                    std::ofstream output(
                        fullPath,
                        std::ios::binary
                    );

                    if (!output) {
                        throw std::runtime_error(
                            "Impossible d'enregistrer une photo."
                        );
                    }

                    output.write(
                        file.content.data(),
                        static_cast<std::streamsize>(
                            file.content.size()
                        )
                    );

                    output.close();

                    if (!output) {
                        std::error_code ec;
                        fs::remove(fullPath, ec);

                        throw std::runtime_error(
                            "Erreur pendant l'enregistrement d'une photo."
                        );
                    }

                    createdFiles.push_back(fullPath);

                    savedPhotos.push_back(
                        "/uploads/crops/" + filename
                    );
                }

                // Enregistrement des chemins dans MariaDB.

                if (!database.addCropPhotos(
                        cropId,
                        cultivatorId,
                        savedPhotos)) {

                    throw std::runtime_error(
                        database.getError()
                    );
                }
            }
            catch (const std::exception& error) {

                // Suppression des fichiers en cas d'echec.

                for (const fs::path& file : createdFiles) {
                    std::error_code ec;
                    fs::remove(file, ec);
                }

                sendJson(response, 400, {
                    {"success", false},
                    {"message", error.what()}
                });

                return;
            }

            sendJson(response, 201, {
                {"success", true},
                {"message", "Photos enregistrees avec succes."},
                {"count", savedPhotos.size()},
                {"photos", savedPhotos}
            });
        }
    );

    // -------------------------------------------------
    // 4. MODIFIER UNE CULTURE
    // PUT /api/cultivator/crops/:id
    // -------------------------------------------------

    server.Put(
        R"(/api/cultivator/crops/([0-9]+))",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            unsigned long long cropId = 0;

            if (!parsePositiveId(
                    request.matches[1].str(),
                    cropId)) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant de culture invalide."}
                });

                return;
            }

            json data;

            if (!parseJson(request, data, response)) {
                return;
            }

            unsigned long long cultivatorId = 0;

            if (!getUnsignedId(
                    data,
                    "cultivatorId",
                    cultivatorId)) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message",
                     "Identifiant du cultivateur invalide."}
                });

                return;
            }

            CropReport crop{};

            crop.cultivatorId = cultivatorId;

            if (!readCropData(data, crop, true)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message",
                     "Les informations de la culture sont invalides."}
                });

                return;
            }

            if (!database.updateCrop(
                    cropId,
                    cultivatorId,
                    crop)) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message", database.getError()}
                });

                return;
            }

            sendJson(response, 200, {
                {"success", true},
                {"message", "Culture modifiee avec succes."}
            });
        }
    );

    // -------------------------------------------------
    // 5. SIGNALER L'ETAT D'UNE CULTURE
    // PUT /api/cultivator/crops/:id/status
    // -------------------------------------------------

    server.Put(
        R"(/api/cultivator/crops/([0-9]+)/status)",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            unsigned long long cropId = 0;

            if (!parsePositiveId(
                    request.matches[1].str(),
                    cropId)) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant de culture invalide."}
                });

                return;
            }

            json data;

            if (!parseJson(request, data, response)) {
                return;
            }

            unsigned long long cultivatorId = 0;

            if (!getUnsignedId(
                    data,
                    "cultivatorId",
                    cultivatorId)) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message",
                     "Identifiant du cultivateur invalide."}
                });

                return;
            }

            std::string status;

            if (!getString(data, "status", status)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message",
                     "Le statut de la culture est manquant ou invalide."}
                });

                return;
            }

            if (status != "presque_mure" &&
                status != "prete" &&
                status != "recoltee") {

                sendJson(response, 400, {
                    {"success", false},
                    {"message",
                     "Statut invalide. Valeurs acceptees : presque_mure, prete, recoltee."}
                });

                return;
            }

            if (!database.updateCropStatus(
                    cropId,
                    cultivatorId,
                    status)) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message", database.getError()}
                });

                return;
            }

            sendJson(response, 200, {
                {"success", true},
                {"message",
                 "Etat de la culture mis a jour avec succes."}
            });
        }
    );

    // -------------------------------------------------
    // 6. SUPPRIMER UNE CULTURE
    // DELETE /api/cultivator/crops/:id?cultivator_id=1
    // -------------------------------------------------

    server.Delete(
        R"(/api/cultivator/crops/([0-9]+))",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            unsigned long long cropId = 0;

            if (!parsePositiveId(
                    request.matches[1].str(),
                    cropId)) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant de culture invalide."}
                });

                return;
            }

            if (!request.has_param("cultivator_id")) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message",
                     "Identifiant du cultivateur manquant."}
                });

                return;
            }

            unsigned long long cultivatorId = 0;

            if (!parsePositiveId(
                    request.get_param_value("cultivator_id"),
                    cultivatorId)) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message",
                     "Identifiant du cultivateur invalide."}
                });

                return;
            }

            if (!database.deleteCrop(
                    cropId,
                    cultivatorId)) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message", database.getError()}
                });

                return;
            }

            sendJson(response, 200, {
                {"success", true},
                {"message", "Culture supprimee avec succes."}
            });
        }
    );

    // =================================================
    // GESTION DE LA MESSAGERIE
    // =================================================

    // -------------------------------------------------
    // 1. RECHERCHER LES UTILISATEURS
    // GET /api/messages/users?user_id=1&search=nom
    // -------------------------------------------------

    server.Get(
        "/api/messages/users",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            if (!request.has_param("user_id")) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant utilisateur manquant."}
                });
                return;
            }

            unsigned long long userId = 0;

            if (!parsePositiveId(
                    request.get_param_value("user_id"),
                    userId)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant utilisateur invalide."}
                });
                return;
            }

            std::string search;

            if (request.has_param("search")) {
                search = request.get_param_value("search");
            }

            std::vector<MessageUser> users;

            if (!database.searchMessageUsers(
                    userId,
                    search,
                    users)) {
                sendJson(response, 500, {
                    {"success", false},
                    {"message", "Impossible de rechercher les utilisateurs."}
                });
                return;
            }

            json result = json::array();

            for (const MessageUser& user : users) {
                result.push_back({
                    {"id", user.id},
                    {"full_name", user.fullName},
                    {"role", user.role}
                });
            }

            sendJson(response, 200, {
                {"success", true},
                {"users", result}
            });
        }
    );

    // -------------------------------------------------
    // 2. RECUPERER LES CONVERSATIONS
    // GET /api/messages/conversations?user_id=1
    // -------------------------------------------------

    server.Get(
        "/api/messages/conversations",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            if (!request.has_param("user_id")) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant utilisateur manquant."}
                });
                return;
            }

            unsigned long long userId = 0;

            if (!parsePositiveId(
                    request.get_param_value("user_id"),
                    userId)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant utilisateur invalide."}
                });
                return;
            }

            std::vector<Conversation> conversations;

            if (!database.getConversations(
                    userId,
                    conversations)) {
                sendJson(response, 500, {
                    {"success", false},
                    {"message", "Impossible de recuperer les conversations."}
                });
                return;
            }

            json result = json::array();

            for (const Conversation& conversation : conversations) {
                result.push_back({
                    {"id", conversation.id},
                    {"other_user_id", conversation.otherUserId},
                    {"other_full_name", conversation.otherFullName},
                    {"other_role", conversation.otherRole},
                    {"last_message", conversation.lastMessage},
                    {"last_message_at", conversation.lastMessageAt},
                    {"unread_count", conversation.unreadCount}
                });
            }

            sendJson(response, 200, {
                {"success", true},
                {"count", conversations.size()},
                {"conversations", result}
            });
        }
    );

    // -------------------------------------------------
    // 3. CREER OU RECUPERER UNE CONVERSATION
    // POST /api/messages/conversations
    // -------------------------------------------------

    server.Post(
        "/api/messages/conversations",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            json data;

            if (!parseJson(request, data, response)) {
                return;
            }

            unsigned long long userId = 0;
            unsigned long long recipientId = 0;

            if (!getUnsignedId(data, "user_id", userId) ||
                !getUnsignedId(data, "recipient_id", recipientId)) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiants des utilisateurs invalides."}
                });
                return;
            }

            if (userId == recipientId) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Vous ne pouvez pas ouvrir une conversation avec vous-meme."}
                });
                return;
            }

            unsigned long long conversationId = 0;

            if (!database.openConversation(
                    userId,
                    recipientId,
                    conversationId)) {

                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Impossible d'ouvrir cette conversation."}
                });
                return;
            }

            sendJson(response, 200, {
                {"success", true},
                {"message", "Conversation ouverte avec succes."},
                {"conversation_id", conversationId}
            });
        }
    );

    // -------------------------------------------------
    // 4. RECUPERER LES MESSAGES D'UNE CONVERSATION
    // GET /api/messages/conversations/:id?user_id=1
    // -------------------------------------------------

    server.Get(
        R"(/api/messages/conversations/([0-9]+))",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            unsigned long long conversationId = 0;

            if (!parsePositiveId(
                    request.matches[1].str(),
                    conversationId)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant de conversation invalide."}
                });
                return;
            }

            if (!request.has_param("user_id")) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant utilisateur manquant."}
                });
                return;
            }

            unsigned long long userId = 0;

            if (!parsePositiveId(
                    request.get_param_value("user_id"),
                    userId)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant utilisateur invalide."}
                });
                return;
            }

            std::vector<ChatMessage> messages;

            if (!database.getMessages(
                    conversationId,
                    userId,
                    messages)) {
                sendJson(response, 403, {
                    {"success", false},
                    {"message", "Impossible d'acceder a cette conversation."}
                });
                return;
            }

            json result = json::array();

            for (const ChatMessage& message : messages) {
                result.push_back({
                    {"id", message.id},
                    {"sender_id", message.senderId},
                    {"message", message.message},
                    {"is_read", message.isRead},
                    {"created_at", message.createdAt}
                });
            }

            sendJson(response, 200, {
                {"success", true},
                {"count", messages.size()},
                {"messages", result}
            });
        }
    );

    // -------------------------------------------------
    // 5. ENVOYER UN MESSAGE
    // POST /api/messages/conversations/:id
    // -------------------------------------------------

    server.Post(
        R"(/api/messages/conversations/([0-9]+))",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            unsigned long long conversationId = 0;

            if (!parsePositiveId(
                    request.matches[1].str(),
                    conversationId)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant de conversation invalide."}
                });
                return;
            }

            json data;

            if (!parseJson(request, data, response)) {
                return;
            }

            unsigned long long senderId = 0;
            std::string message;

            if (!getUnsignedId(data, "sender_id", senderId) ||
                !getString(data, "message", message)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Expediteur ou contenu du message invalide."}
                });
                return;
            }

            if (message.size() > 5000) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Le message ne doit pas depasser 5000 caracteres."}
                });
                return;
            }

            if (!database.sendMessage(
                    conversationId,
                    senderId,
                    message)) {
                sendJson(response, 403, {
                    {"success", false},
                    {"message", "Impossible d'envoyer ce message."}
                });
                return;
            }

            sendJson(response, 201, {
                {"success", true},
                {"message", "Message envoye avec succes."}
            });
        }
    );


    // =================================================
    // GESTION DES NOTIFICATIONS
    // =================================================

    // -------------------------------------------------
    // 1. RECUPERER LES NOTIFICATIONS
    // GET /api/notifications?user_id=1
    // -------------------------------------------------

    server.Get(
        "/api/notifications",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            if (!request.has_param("user_id")) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant utilisateur manquant."}
                });
                return;
            }

            unsigned long long userId = 0;

            if (!parsePositiveId(
                    request.get_param_value("user_id"),
                    userId)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant utilisateur invalide."}
                });
                return;
            }

            std::vector<Notification> notifications;

            if (!database.getNotifications(userId, notifications)) {
                sendJson(response, 500, {
                    {"success", false},
                    {"message", database.getError()}
                });
                return;
            }

            json result = json::array();

            for (const Notification& notification : notifications) {
                result.push_back({
                    {"id", notification.id},
                    {"title", notification.title},
                    {"message", notification.message},
                    {"type", notification.type},
                    {"related_id", notification.relatedId},
                    {"is_read", notification.isRead},
                    {"created_at", notification.createdAt}
                });
            }

            sendJson(response, 200, {
                {"success", true},
                {"count", notifications.size()},
                {"notifications", result}
            });
        }
    );

    // -------------------------------------------------
    // 2. COMPTER LES NOTIFICATIONS NON LUES
    // GET /api/notifications/unread-count?user_id=1
    // -------------------------------------------------

    server.Get(
        "/api/notifications/unread-count",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            if (!request.has_param("user_id")) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant utilisateur manquant."}
                });
                return;
            }

            unsigned long long userId = 0;

            if (!parsePositiveId(
                    request.get_param_value("user_id"),
                    userId)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant utilisateur invalide."}
                });
                return;
            }

            unsigned int count = 0;

            if (!database.getUnreadNotificationsCount(userId, count)) {
                sendJson(response, 500, {
                    {"success", false},
                    {"message", database.getError()}
                });
                return;
            }

            sendJson(response, 200, {
                {"success", true},
                {"unread_count", count}
            });
        }
    );

    // -------------------------------------------------
    // 3. MARQUER UNE NOTIFICATION COMME LUE
    // PUT /api/notifications/read
    // -------------------------------------------------

    server.Put(
        "/api/notifications/read",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            json data;

            if (!parseJson(request, data, response)) {
                return;
            }

            unsigned long long notificationId = 0;
            unsigned long long userId = 0;

            if (!getUnsignedId(data, "notification_id", notificationId) ||
                !getUnsignedId(data, "user_id", userId)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiants de notification invalides."}
                });
                return;
            }

            if (!database.markNotificationAsRead(
                    notificationId,
                    userId)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", database.getError()}
                });
                return;
            }

            sendJson(response, 200, {
                {"success", true},
                {"message", "Notification marquee comme lue."}
            });
        }
    );

    // -------------------------------------------------
    // 4. CREER UNE NOTIFICATION
    // POST /api/notifications
    // -------------------------------------------------

    server.Post(
        "/api/notifications",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            json data;

            if (!parseJson(request, data, response)) {
                return;
            }

            unsigned long long userId = 0;
            unsigned long long relatedId = 0;

            std::string title;
            std::string message;
            std::string type;

            if (!getUnsignedId(data, "user_id", userId) ||
                !getString(data, "title", title) ||
                !getString(data, "message", message) ||
                !getString(data, "type", type, false)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Donnees de notification invalides."}
                });
                return;
            }

            if (data.contains("related_id") &&
                !data["related_id"].is_null() &&
                !getUnsignedId(data, "related_id", relatedId)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant associe invalide."}
                });
                return;
            }

            if (!database.createNotification(
                    userId,
                    title,
                    message,
                    type,
                    relatedId)) {
                sendJson(response, 500, {
                    {"success", false},
                    {"message", database.getError()}
                });
                return;
            }

            sendJson(response, 201, {
                {"success", true},
                {"message", "Notification creee avec succes."}
            });
        }
    );



    // -------------------------------------------------

    // CREATION DE COMMANDE
    server.Post("/api/orders",
        [this](const httplib::Request& request,
               httplib::Response& response) {
            json data;
            if (!parseJson(request, data, response)) return;

            unsigned long long clientId = 0;
            if (!getUnsignedId(data, "client_id", clientId) ||
                !data.contains("delivery_fee") ||
                !data["delivery_fee"].is_number()) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Informations de commande invalides."}
                });
                return;
            }

            double fee = data["delivery_fee"].get<double>();
            std::string address = data.value("address", std::string(""));
            std::string city = data.value("city", std::string(""));
            std::vector<ClientOrder> orders;

            if (!database.createOrdersFromCart(
                    clientId, address, city, fee, orders)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", database.getError()}
                });
                return;
            }

            json result = json::array();
            double total = 0;
            for (const auto& order : orders) {
                result.push_back({
                    {"id", order.id},
                    {"orderNumber", order.orderNumber},
                    {"totalAmount", order.totalAmount},
                    {"status", order.status}
                });
                total += order.totalAmount;
            }

            sendJson(response, 201, {
                {"success", true},
                {"message", "Commande enregistrée avec succès."},
                {"orders", result},
                {"total", total}
            });
        });


    // =================================================
    // EVALUATIONS CLIENT
    // =================================================


    // AVIS RECUS PAR UN COMMERCANT
    // GET /api/merchant/reviews?merchant_id=...
    server.Get("/api/merchant/reviews",
        [this](const httplib::Request& request,
               httplib::Response& response) {
            unsigned long long merchantId = 0;

            if (!request.has_param("merchant_id") ||
                !parsePositiveId(request.get_param_value("merchant_id"), merchantId)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant commercant invalide."}
                });
                return;
            }

            std::vector<MerchantReview> reviews;
            if (!database.getMerchantReviews(merchantId, reviews)) {
                sendJson(response, 500, {
                    {"success", false},
                    {"message", database.getError()}
                });
                return;
            }

            json result = json::array();
            for (const auto& review : reviews) {
                result.push_back({
                    {"id", review.id},
                    {"client_name", review.clientName},
                    {"rating", review.rating},
                    {"comment", review.comment},
                    {"created_at", review.createdAt}
                });
            }

            sendJson(response, 200, {
                {"success", true},
                {"reviews", result},
                {"total", reviews.size()}
            });
        });

    server.Get("/api/reviews/order",
        [this](const httplib::Request& request,
               httplib::Response& response) {
            unsigned long long clientId = 0, orderId = 0;

            if (!request.has_param("client_id") ||
                !request.has_param("order_id") ||
                !parsePositiveId(request.get_param_value("client_id"), clientId) ||
                !parsePositiveId(request.get_param_value("order_id"), orderId)) {
                sendJson(response, 400, {
                    {"success", false}, {"message", "Identifiants invalides."}
                });
                return;
            }

            ReviewOrderInfo info;
            if (!database.getReviewOrderInfo(clientId, orderId, info)) {
                sendJson(response, 404, {
                    {"success", false}, {"message", database.getError()}
                });
                return;
            }

            sendJson(response, 200, {
                {"success", true},
                {"orderId", info.orderId},
                {"orderNumber", info.orderNumber},
                {"merchantId", info.merchantId},
                {"merchantName", info.merchantName},
                {"alreadyReviewed", info.alreadyReviewed},
                {"rating", info.rating},
                {"comment", info.comment}
            });
        });

    server.Post("/api/reviews",
        [this](const httplib::Request& request,
               httplib::Response& response) {
            json data;
            if (!parseJson(request, data, response)) return;

            unsigned long long clientId = 0, orderId = 0;
            if (!getUnsignedId(data, "client_id", clientId) ||
                !getUnsignedId(data, "order_id", orderId) ||
                !data.contains("rating") || !data["rating"].is_number_integer() ||
                !data.contains("comment") || !data["comment"].is_string()) {
                sendJson(response, 400, {
                    {"success", false}, {"message", "Informations d'evaluation invalides."}
                });
                return;
            }

            int rating = data["rating"].get<int>();
            std::string comment = data["comment"].get<std::string>();

            if (rating < 1 || rating > 5) {
                sendJson(response, 400, {
                    {"success", false}, {"message", "La note doit etre entre 1 et 5."}
                });
                return;
            }

            if (!database.createReview(clientId, orderId,
                    static_cast<unsigned int>(rating), comment)) {
                sendJson(response, 400, {
                    {"success", false}, {"message", database.getError()}
                });
                return;
            }

            sendJson(response, 201, {
                {"success", true},
                {"message", "Votre evaluation a ete enregistree."}
            });
        });

// PANIER CLIENT
    // -------------------------------------------------


    // -------------------------------------------------
    // FAVORIS CLIENT
    // -------------------------------------------------

    server.Get(
        "/api/favorites",
        [this](const httplib::Request& request,
               httplib::Response& response) {

            unsigned long long clientId = 0;

            if (!request.has_param("client_id") ||
                !parsePositiveId(request.get_param_value("client_id"), clientId)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant client invalide."}
                });
                return;
            }

            std::vector<Product> products;

            if (!database.getFavorites(clientId, products)) {
                sendJson(response, 500, {
                    {"success", false},
                    {"message", database.getError()}
                });
                return;
            }

            sendJson(response, 200, {
                {"success", true},
                {"items", json::parse(productsToJson(products))},
                {"count", products.size()}
            });
        }
    );

    server.Post(
        "/api/favorites",
        [this](const httplib::Request& request,
               httplib::Response& response) {

            json data;

            if (!parseJson(request, data, response)) return;

            unsigned long long clientId = 0;
            unsigned long long productId = 0;

            if (!getUnsignedId(data, "client_id", clientId) ||
                !getUnsignedId(data, "product_id", productId)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiants invalides."}
                });
                return;
            }

            if (!database.addFavorite(clientId, productId)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", database.getError()}
                });
                return;
            }

            sendJson(response, 201, {
                {"success", true},
                {"message", "Produit ajouté aux favoris."}
            });
        }
    );

    server.Delete(
        R"(/api/favorites/([0-9]+))",
        [this](const httplib::Request& request,
               httplib::Response& response) {

            unsigned long long productId = 0;
            unsigned long long clientId = 0;

            if (!parsePositiveId(request.matches[1], productId) ||
                !request.has_param("client_id") ||
                !parsePositiveId(request.get_param_value("client_id"), clientId)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiants invalides."}
                });
                return;
            }

            if (!database.removeFavorite(clientId, productId)) {
                sendJson(response, 500, {
                    {"success", false},
                    {"message", database.getError()}
                });
                return;
            }

            sendJson(response, 200, {
                {"success", true},
                {"message", "Favori supprimé."}
            });
        }
    );

    server.Get(
        "/api/cart",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            unsigned long long clientId = 0;

            if (!request.has_param("client_id") ||
                !parsePositiveId(
                    request.get_param_value("client_id"),
                    clientId)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant client invalide."}
                });
                return;
            }

            std::vector<CartItem> items;

            if (!database.getCartItems(clientId, items)) {
                sendJson(response, 500, {
                    {"success", false},
                    {"message", database.getError()}
                });
                return;
            }

            json result = json::array();
            double total = 0.0;

            for (const CartItem& item : items) {
                result.push_back({
                    {"id", item.id},
                    {"productId", item.productId},
                    {"merchantId", item.merchantId},
                    {"productName", item.productName},
                    {"merchantName", item.merchantName},
                    {"image", item.image},
                    {"unit", item.unit},
                    {"unitPrice", item.unitPrice},
                    {"quantity", item.quantity},
                    {"availableStock", item.availableStock},
                    {"subtotal", item.subtotal}
                });

                total += item.subtotal;
            }

            sendJson(response, 200, {
                {"success", true},
                {"items", result},
                {"count", items.size()},
                {"total", total}
            });
        }
    );

    server.Post(
        "/api/cart/items",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            json data;

            if (!parseJson(request, data, response)) {
                return;
            }

            unsigned long long clientId = 0;
            unsigned long long productId = 0;
            double quantity = 0.0;

            if (!getUnsignedId(data, "client_id", clientId) ||
                !getUnsignedId(data, "product_id", productId) ||
                !data.contains("quantity") ||
                !data["quantity"].is_number()) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiants ou quantite invalides."}
                });
                return;
            }

            quantity = data["quantity"].get<double>();

            if (!std::isfinite(quantity) || quantity <= 0.0) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "La quantite doit etre superieure a zero."}
                });
                return;
            }

            if (!database.addCartItem(clientId, productId, quantity)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", database.getError()}
                });
                return;
            }

            sendJson(response, 201, {
                {"success", true},
                {"message", "Produit ajoute au panier."}
            });
        }
    );

    server.Put(
        R"(/api/cart/items/([0-9]+))",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            unsigned long long productId = 0;

            if (!parsePositiveId(request.matches[1], productId)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant produit invalide."}
                });
                return;
            }

            json data;

            if (!parseJson(request, data, response)) {
                return;
            }

            unsigned long long clientId = 0;

            if (!getUnsignedId(data, "client_id", clientId) ||
                !data.contains("quantity") ||
                !data["quantity"].is_number()) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant client ou quantite invalide."}
                });
                return;
            }

            double quantity = data["quantity"].get<double>();

            if (!std::isfinite(quantity) || quantity <= 0.0) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "La quantite doit etre superieure a zero."}
                });
                return;
            }

            if (!database.updateCartItem(clientId, productId, quantity)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", database.getError()}
                });
                return;
            }

            sendJson(response, 200, {
                {"success", true},
                {"message", "Quantite du panier mise a jour."}
            });
        }
    );

    server.Delete(
        R"(/api/cart/items/([0-9]+))",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            unsigned long long productId = 0;
            unsigned long long clientId = 0;

            if (!parsePositiveId(request.matches[1], productId) ||
                !request.has_param("client_id") ||
                !parsePositiveId(
                    request.get_param_value("client_id"),
                    clientId)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiants invalides."}
                });
                return;
            }

            if (!database.removeCartItem(clientId, productId)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", database.getError()}
                });
                return;
            }

            sendJson(response, 200, {
                {"success", true},
                {"message", "Produit retire du panier."}
            });
        }
    );

    server.Delete(
        "/api/cart",
        [this](
            const httplib::Request& request,
            httplib::Response& response) {

            unsigned long long clientId = 0;

            if (!request.has_param("client_id") ||
                !parsePositiveId(
                    request.get_param_value("client_id"),
                    clientId)) {
                sendJson(response, 400, {
                    {"success", false},
                    {"message", "Identifiant client invalide."}
                });
                return;
            }

            if (!database.clearCart(clientId)) {
                sendJson(response, 500, {
                    {"success", false},
                    {"message", database.getError()}
                });
                return;
            }

            sendJson(response, 200, {
                {"success", true},
                {"message", "Panier vide."}
            });
        }
    );

}

// =====================================================
// DEMARRAGE DU SERVEUR HTTP
// =====================================================

void Api::start(int port)
{
    std::cout
        << "\n===================================="
        << std::endl;

    std::cout
        << "       AGROMARCHE - API HTTP"
        << std::endl;

    std::cout
        << "===================================="
        << std::endl;

    std::cout
        << "Serveur : http://localhost:"
        << port
        << std::endl;

    std::cout
        << "\nRoutes disponibles :"
        << std::endl;

    std::cout << "GET    /api/health" << std::endl;
    std::cout << "GET    /api/categories" << std::endl;
    std::cout << "GET    /api/products" << std::endl;
    std::cout << "GET    /api/notifications" << std::endl;
    std::cout << "GET    /api/notifications/unread-count" << std::endl;
    std::cout << "PUT    /api/notifications/read" << std::endl;

    std::cout << "POST   /api/login" << std::endl;
    std::cout << "POST   /api/register/cultivator" << std::endl;
    std::cout << "POST   /api/register/merchant" << std::endl;
    std::cout << "POST   /api/register/client" << std::endl;

    std::cout << "GET    /api/cultivator/crops" << std::endl;
    std::cout << "POST   /api/cultivator/crops" << std::endl;

    std::cout
        << "POST   /api/cultivator/crops/:id/photos"
        << std::endl;

    std::cout << "PUT    /api/cultivator/crops/:id" << std::endl;

    std::cout
        << "PUT    /api/cultivator/crops/:id/status"
        << std::endl;

    std::cout
        << "DELETE /api/cultivator/crops/:id"
        << std::endl;

    std::cout
        << "===================================="
        << std::endl;

    if (!server.listen("0.0.0.0", port)) {
        std::cerr
            << "Erreur : impossible de demarrer le serveur HTTP."
            << std::endl;
    }
}