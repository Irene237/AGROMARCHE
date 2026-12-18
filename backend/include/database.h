#ifndef DATABASE_H
#define DATABASE_H

#include <mysql.h>
#include <string>
#include <vector>

struct ClientProfile {
    unsigned long long id = 0;
    std::string fullName, email, phone, address, city;
};

// ==========================================
// STRUCTURE CATEGORIE
// ==========================================



struct MerchantReview {
    unsigned long long id = 0;
    std::string clientName;
    unsigned int rating = 0;
    std::string comment;
    std::string createdAt;
};

struct ReviewOrderInfo {
    unsigned long long orderId = 0;
    unsigned long long merchantId = 0;
    std::string orderNumber;
    std::string merchantName;
    unsigned int rating = 0;
    std::string comment;
    bool alreadyReviewed = false;
};

struct Category {
    unsigned long long id = 0;
    std::string name;
    std::string description;
};

// ==========================================
// STRUCTURE PRODUIT
// ==========================================

struct Product {
    unsigned long long id = 0;
    unsigned long long merchantId = 0;
    unsigned long long categoryId = 0;

    std::string merchantName;
    std::string categoryName;

    std::string name;
    std::string description;

    double purchasePrice = 0.0;
    double sellingPrice = 0.0;
    double quantity = 0.0;

    std::string unit;
    std::string location;
    std::string image;
    std::string status;
};

// ==========================================
// STRUCTURE UTILISATEUR AUTHENTIFIE
// ==========================================

struct AuthenticatedUser {
    unsigned long long id = 0;

    std::string fullName;
    std::string email;
    std::string phone;
    std::string role;
};

// ==========================================
// STRUCTURE PROFIL CULTIVATEUR
// ==========================================

struct CultivatorProfile {
    unsigned long long id = 0;

    std::string fullName;
    std::string email;
    std::string phone;
    std::string profilePhoto;

    std::string farmName;
    std::string location;
    std::string description;

    unsigned long long totalCrops = 0;
    unsigned long long harvestedCrops = 0;
};

// ==========================================
// STRUCTURE TABLEAU DE BORD COMMERCANT
// ==========================================

struct MerchantDashboard {
    unsigned long long id = 0;

    std::string fullName;
    std::string email;
    std::string phone;
    std::string profilePhoto;

    std::string businessName;
    std::string businessType;
    std::string location;
    std::string description;

    unsigned long long totalProducts = 0;
    unsigned long long totalOrders = 0;
    unsigned long long totalReviews = 0;

    double totalRevenue = 0.0;
    double averageRating = 0.0;
};

// ==========================================
// STRUCTURE CULTURE
// ==========================================

struct CropReport {
    unsigned long long id = 0;
    unsigned long long cultivatorId = 0;

    std::string cropName;

    double quantity = 0.0;
    double pricePerKg = 0.0;

    std::string unit;
    std::string location;

    std::string plantingDate;
    std::string expectedHarvestDate;
    std::string harvestDate;
    std::string createdAt;

    std::string status;
    std::string description;

    std::string photo;
    std::vector<std::string> photos;
};

// ==========================================
// STRUCTURES MESSAGERIE
// ==========================================

struct MessageUser {
    unsigned long long id = 0;
    std::string fullName;
    std::string role;
};

struct Conversation {
    unsigned long long id = 0;
    unsigned long long otherUserId = 0;

    std::string otherFullName;
    std::string otherRole;

    std::string lastMessage;
    std::string lastMessageAt;

    unsigned int unreadCount = 0;
};

struct ChatMessage {
    unsigned long long id = 0;
    unsigned long long senderId = 0;

    std::string message;

    bool isRead = false;
    std::string createdAt;
};

// ==========================================
// STRUCTURE NOTIFICATION
// ==========================================

struct Notification {
    unsigned long long id = 0;
    unsigned long long userId = 0;
    unsigned long long relatedId = 0;

    std::string title;
    std::string message;
    std::string type;
    std::string createdAt;

    bool isRead = false;
};

// ==========================================
// STRUCTURES COMMANDES COMMERCANT
// ==========================================

struct OrderItem {
    unsigned long long id = 0;
    std::string productName;
    double quantity = 0.0;
    double unitPrice = 0.0;
    double subtotal = 0.0;
};

struct MerchantOrder {
    unsigned long long id = 0;

    std::string orderNumber;
    std::string clientName;
    std::string address;
    std::string city;

    double subtotal = 0.0;
    double deliveryFee = 0.0;
    double totalAmount = 0.0;

    std::string status;
    std::string createdAt;

    std::vector<OrderItem> items;
};

// ==========================================
// STRUCTURES PANIER CLIENT
// ==========================================

struct CartItem {
    unsigned long long id = 0;
    unsigned long long productId = 0;
    unsigned long long merchantId = 0;

    std::string productName;
    std::string merchantName;
    std::string image;
    std::string unit;

    double unitPrice = 0.0;
    double quantity = 0.0;
    double availableStock = 0.0;
    double subtotal = 0.0;
};

// ==========================================
// STRUCTURES COMMANDES CLIENT
// ==========================================

struct ClientOrderItem {
    unsigned long long id = 0;
    unsigned long long productId = 0;

    std::string productName;

    double quantity = 0.0;
    double unitPrice = 0.0;
    double subtotal = 0.0;
};

struct ClientOrder {
    unsigned long long id = 0;

    std::string orderNumber;
    std::string address;
    std::string city;
    std::string status;
    std::string createdAt;

    double subtotal = 0.0;
    double deliveryFee = 0.0;
    double totalAmount = 0.0;

    std::vector<ClientOrderItem> items;
};

// ==========================================
// CLASSE DATABASE
// ==========================================


class Database {

private:

    MYSQL* connection;
    std::string lastError;

public:

    // ======================================
    // CONSTRUCTEUR ET DESTRUCTEUR
    // ======================================

    Database();
    ~Database();

    // ======================================
    // CONNEXION A MARIA DB
    // ======================================

    bool connect(
        const char* host,
        const char* user,
        const char* password,
        const char* database,
        unsigned int port
    );

    void disconnect();

    bool isConnected() const;

    std::string getError() const;

    // ======================================
    // GESTION DES CATEGORIES
    // ======================================

    bool getCategories(
        std::vector<Category>& categories
    );

    // ======================================
    // GESTION DES PRODUITS
    // ======================================

    bool getProducts(
        std::vector<Product>& products,
        unsigned long long merchantId = 0
    );

    bool getFavorites(
        unsigned long long clientId,
        std::vector<Product>& products
    );

    bool addFavorite(
        unsigned long long clientId,
        unsigned long long productId
    );

    bool removeFavorite(
        unsigned long long clientId,
        unsigned long long productId
    );

    bool addProduct(
        const Product& product
    );

    bool updateProduct(
        unsigned long long productId,
        unsigned long long merchantId,
        const Product& product
    );

    // ======================================
    // INSCRIPTION D'UN CULTIVATEUR
    // ======================================

    bool registerCultivator(
        const std::string& fullName,
        const std::string& email,
        const std::string& phone,
        const std::string& password,
        const std::string& farmName,
        const std::string& location
    );

    // ======================================
    // INSCRIPTION D'UN COMMERCANT
    // ======================================

    bool registerMerchant(
        const std::string& fullName,
        const std::string& email,
        const std::string& phone,
        const std::string& password,
        const std::string& businessName,
        const std::string& businessType,
        const std::string& location,
        unsigned long long& userId
    );

    // ======================================
    // INSCRIPTION D'UN CLIENT
    // ======================================

    bool registerClient(
        const std::string& fullName,
        const std::string& email,
        const std::string& phone,
        const std::string& password,
        const std::string& address,
        const std::string& city,
        unsigned long long& createdUserId
    );

    // ======================================
    // PROFIL CULTIVATEUR
    // ======================================

    bool getClientProfile(unsigned long long clientId, ClientProfile& profile);
    bool updateClientProfile(unsigned long long clientId,
        const std::string& fullName, const std::string& email,
        const std::string& phone, const std::string& address,
        const std::string& city);

    bool getCultivatorProfile(
        unsigned long long cultivatorId,
        CultivatorProfile& profile
    );

    // ======================================
    // TABLEAU DE BORD COMMERCANT
    // ======================================

    bool getMerchantDashboard(
        unsigned long long merchantId,
        MerchantDashboard& dashboard
    );


    bool updateMerchantProfile(
        unsigned long long merchantId,
        const std::string& fullName,
        const std::string& email,
        const std::string& phone,
        const std::string& businessName,
        const std::string& businessType,
        const std::string& location,
        const std::string& description
    );


    // ======================================
    // GESTION DES VENTES COMMERCANT
    // ======================================

    bool getMerchantOrders(
        unsigned long long merchantId,
        std::vector<MerchantOrder>& orders
    );

    bool updateMerchantOrderStatus(
        unsigned long long orderId,
        unsigned long long merchantId,
        const std::string& status
    );

    // ======================================
    // GESTION DES CULTURES
    // ======================================

    bool getCultivatorCrops(
        unsigned long long cultivatorId,
        std::vector<CropReport>& crops
    );

    bool addCrop(
        const CropReport& crop,
        unsigned long long* insertedId = nullptr
    );

    bool addCropPhotos(
        unsigned long long cropId,
        unsigned long long cultivatorId,
        const std::vector<std::string>& photos
    );

    bool updateCrop(
        unsigned long long cropId,
        unsigned long long cultivatorId,
        const CropReport& crop
    );

    bool deleteCrop(
        unsigned long long cropId,
        unsigned long long cultivatorId
    );

    bool updateCropStatus(
        unsigned long long cropId,
        unsigned long long cultivatorId,
        const std::string& status
    );

    // ======================================
    // MESSAGERIE
    // ======================================

    // Rechercher les autres utilisateurs.
    bool searchMessageUsers(
        unsigned long long currentUserId,
        const std::string& search,
        std::vector<MessageUser>& users
    );

    // Récupérer les conversations d'un utilisateur.
    bool getConversations(
        unsigned long long userId,
        std::vector<Conversation>& conversations
    );

    // Créer ou récupérer une conversation.
    bool openConversation(
        unsigned long long userId,
        unsigned long long recipientId,
        unsigned long long& conversationId
    );

    // Récupérer les messages et marquer les messages reçus comme lus.
    bool getMessages(
        unsigned long long conversationId,
        unsigned long long userId,
        std::vector<ChatMessage>& messages
    );

    // Envoyer un message.
    bool sendMessage(
        unsigned long long conversationId,
        unsigned long long senderId,
        const std::string& message
    );

    // ======================================
    // GESTION DES NOTIFICATIONS
    // ======================================

    // Récupérer les notifications d'un utilisateur.
    bool createNotification(
        unsigned long long userId,
        const std::string& title,
        const std::string& message,
        const std::string& type,
        unsigned long long relatedId = 0
    );

    bool notifyActiveClientsAboutProduct(
        const std::string& productName
    );

    bool getNotifications(
        unsigned long long userId,
        std::vector<Notification>& notifications
    );

    // Compter les notifications non lues.
    bool getUnreadNotificationsCount(
        unsigned long long userId,
        unsigned int& count
    );

    // Marquer une notification comme lue.
    bool markNotificationAsRead(
        unsigned long long notificationId,
        unsigned long long userId
    );

    // ======================================
    // GESTION DU PANIER CLIENT
    // ======================================

    bool getCartItems(
        unsigned long long clientId,
        std::vector<CartItem>& items
    );

    bool addCartItem(
        unsigned long long clientId,
        unsigned long long productId,
        double quantity
    );

    bool updateCartItem(
        unsigned long long clientId,
        unsigned long long productId,
        double quantity
    );

    bool removeCartItem(
        unsigned long long clientId,
        unsigned long long productId
    );

    bool clearCart(
        unsigned long long clientId
    );

    bool createOrdersFromCart(
        unsigned long long clientId,
        const std::string& address,
        const std::string& city,
        double deliveryFee,
        std::vector<ClientOrder>& createdOrders
    );

    bool getClientOrders(
        unsigned long long clientId,
        std::vector<ClientOrder>& orders
    );

    // ======================================
    // AUTHENTIFICATION
    // ======================================

    bool authenticateUser(
        const std::string& identifier,
        const std::string& password,
        AuthenticatedUser& user
    );

    bool getReviewOrderInfo(unsigned long long clientId,
        unsigned long long orderId, ReviewOrderInfo& info);

    bool getMerchantReviews(
        unsigned long long merchantId,
        std::vector<MerchantReview>& reviews
    );

    bool createReview(unsigned long long clientId,
        unsigned long long orderId, unsigned int rating,
        const std::string& comment);

};

#endif