/*
 * =====================================================================
 *  GROCERY STORE — Low-Level Design
 * =====================================================================
 *
 *  DESIGN PATTERNS USED:
 *    1. Strategy Pattern — PaymentStrategy (Cash, Card, UPI)
 *    2. Strategy Pattern — DiscountStrategy (Percentage, Flat, Capped)
 *
 *  CORE FLOW:
 *
 *    Staff sets up store
 *        │
 *        ▼
 *    Customer browses categories/products (only in-stock shown)
 *        │
 *        ▼
 *    Customer adds/removes items to Cart
 *        │
 *        ▼
 *    Customer initiates checkout via CheckoutService
 *        │
 *        ├── 1. Calculate subtotal from cart
 *        ├── 2. Apply coupon discount (if provided)
 *        ├── 3. Add GST (18%)
 *        ├── 4. Process payment via PaymentStrategy
 *        ├── 5. Create Order (snapshot of cart + pricing)
 *        ├── 6. Decrement inventory
 *        ├── 7. Generate Bill (receipt)
 *        └── 8. Clear cart, return Bill to customer
 *
 *  CLASSES:
 *
 *    Product           — id, name, price, category pointer
 *    Category          — id, name, list of products
 *    Cart              — map of product -> quantity, add/remove/clear
 *    OrderLineItem     — snapshot of product name, unit price, qty, line total
 *    Order             — id, line items, payment mode, coupon used, totals
 *    Bill              — wraps an Order, prints itemized receipt
 *    DiscountStrategy  — interface: applyDiscount(subtotal) -> discounted total
 *      PercentageDiscount    — e.g. 10% off
 *      FlatDiscount          — e.g. Rs.100 off
 *      CappedPercentDiscount — e.g. 15% off, max Rs.200
 *    Coupon            — code + DiscountStrategy pointer
 *    PaymentStrategy   — interface: pay(amount) -> bool
 *      CashPayment, CardPayment, UpiPayment
 *    InventoryManager  — stock tracking, add/decrement/check availability
 *    CheckoutService   — orchestrates the full checkout flow
 *    GroceryStore      — facade tying everything together
 *
 *  KEY DECISIONS:
 *    - Cart is runtime-only (owned by customer, cleared after checkout)
 *    - OrderLineItem captures price at time of purchase (price snapshot)
 *    - Out-of-stock products are hidden from browsing
 *    - Payment failure aborts checkout cleanly (nothing created)
 *    - Single-threaded, single-store assumption
 *
 * =====================================================================
 */

#include <iostream>
#include <string>
#include <vector>
#include <map>
#include <unordered_map>
#include <stdexcept>

using namespace std;

// ─────────────────────────────────────────────────────────────────────
//  Forward declarations
// ─────────────────────────────────────────────────────────────────────

class Category;

// ─────────────────────────────────────────────────────────────────────
//  Product
// ─────────────────────────────────────────────────────────────────────

class Product {
public:
    string id;
    string name;
    double price;
    Category* category;

    Product(string id, string name, double price, Category* category)
        : id(id), name(name), price(price), category(category) {}
};

// ─────────────────────────────────────────────────────────────────────
//  Category
// ─────────────────────────────────────────────────────────────────────

class Category {
public:
    string id;
    string name;
    vector<Product*> products;

    Category(string id, string name) : id(id), name(name) {}

    void addProduct(Product* p) {
        products.push_back(p);
    }
};

// ─────────────────────────────────────────────────────────────────────
//  Cart
// ─────────────────────────────────────────────────────────────────────

class Cart {
    map<Product*, int> items;

public:
    void addProduct(Product* p, int qty) {
        items[p] += qty;
        cout << "  [Cart] Added " << qty << "x " << p->name << endl;
    }

    void removeProduct(Product* p, int qty) {
        if (items.find(p) == items.end()) {
            cout << "  [Cart] " << p->name << " not in cart." << endl;
            return;
        }
        items[p] -= qty;
        if (items[p] <= 0) items.erase(p);
        cout << "  [Cart] Removed " << qty << "x " << p->name << endl;
    }

    map<Product*, int>& getItems() { return items; }
    bool isEmpty() { return items.empty(); }

    void clear() { items.clear(); }

    void display() {
        if (items.empty()) {
            cout << "  [Cart] Empty.\n";
            return;
        }
        cout << "\n  ---- Your Cart ----\n";
        double total = 0;
        for (auto& [product, qty] : items) {
            double lineTotal = product->price * qty;
            cout << "  " << product->name << " x" << qty
                 << " @ Rs." << product->price << " = Rs." << lineTotal << endl;
            total += lineTotal;
        }
        cout << "  -------------------\n";
        cout << "  Subtotal: Rs." << total << "\n\n";
    }
};

// ─────────────────────────────────────────────────────────────────────
//  Discount Strategy
// ─────────────────────────────────────────────────────────────────────

class DiscountStrategy {
public:
    virtual double applyDiscount(double subtotal) = 0;
    virtual string describe() = 0;
    virtual ~DiscountStrategy() = default;
};

class PercentageDiscount : public DiscountStrategy {
    double percent;
public:
    PercentageDiscount(double percent) : percent(percent) {}

    double applyDiscount(double subtotal) override {
        return subtotal * (1.0 - percent / 100.0);
    }

    string describe() override {
        return to_string((int)percent) + "% off";
    }
};

class FlatDiscount : public DiscountStrategy {
    double amount;
public:
    FlatDiscount(double amount) : amount(amount) {}

    double applyDiscount(double subtotal) override {
        double result = subtotal - amount;
        return result > 0 ? result : 0;
    }

    string describe() override {
        return "Rs." + to_string((int)amount) + " off";
    }
};

class CappedPercentDiscount : public DiscountStrategy {
    double percent;
    double maxDiscount;
public:
    CappedPercentDiscount(double percent, double maxDiscount)
        : percent(percent), maxDiscount(maxDiscount) {}

    double applyDiscount(double subtotal) override {
        double discount = subtotal * percent / 100.0;
        if (discount > maxDiscount) discount = maxDiscount;
        return subtotal - discount;
    }

    string describe() override {
        return to_string((int)percent) + "% off (max Rs." + to_string((int)maxDiscount) + ")";
    }
};

// ─────────────────────────────────────────────────────────────────────
//  Coupon
// ─────────────────────────────────────────────────────────────────────

class Coupon {
public:
    string code;
    DiscountStrategy* strategy;

    Coupon(string code, DiscountStrategy* strategy)
        : code(code), strategy(strategy) {}
};

// ─────────────────────────────────────────────────────────────────────
//  Payment Strategy
// ─────────────────────────────────────────────────────────────────────

class PaymentStrategy {
public:
    virtual bool pay(double amount) = 0;
    virtual string getName() = 0;
    virtual ~PaymentStrategy() = default;
};

class CashPayment : public PaymentStrategy {
public:
    bool pay(double amount) override {
        cout << "  [Cash] Paid Rs." << amount << endl;
        return true;
    }
    string getName() override { return "CASH"; }
};

class CardPayment : public PaymentStrategy {
    string cardNumber;
public:
    CardPayment(string cardNumber) : cardNumber(cardNumber) {}

    bool pay(double amount) override {
        cout << "  [Card] Charged Rs." << amount << " on card ending "
             << cardNumber.substr(cardNumber.size() - 4) << endl;
        return true;
    }
    string getName() override { return "CARD"; }
};

class UpiPayment : public PaymentStrategy {
    string upiId;
public:
    UpiPayment(string upiId) : upiId(upiId) {}

    bool pay(double amount) override {
        cout << "  [UPI] Rs." << amount << " paid via " << upiId << endl;
        return true;
    }
    string getName() override { return "UPI"; }
};

// ─────────────────────────────────────────────────────────────────────
//  Order Line Item — price snapshot at time of purchase
// ─────────────────────────────────────────────────────────────────────

struct OrderLineItem {
    string productName;
    int quantity;
    double unitPrice;
    double lineTotal;
};

// ─────────────────────────────────────────────────────────────────────
//  Order
// ─────────────────────────────────────────────────────────────────────

class Order {
public:
    string id;
    vector<OrderLineItem> lineItems;
    string paymentMode;
    string couponUsed;
    double subtotal;
    double discount;
    double gst;
    double total;

    Order(string id) : id(id), subtotal(0), discount(0), gst(0), total(0) {}

    void addLineItem(OrderLineItem item) {
        lineItems.push_back(item);
    }
};

// ─────────────────────────────────────────────────────────────────────
//  Bill — receipt for a completed order
// ─────────────────────────────────────────────────────────────────────

class Bill {
public:
    string id;
    Order* order;

    Bill(string id, Order* order) : id(id), order(order) {}

    void print() {
        cout << "\n  ============= GROCERY BILL =============\n";
        cout << "  Bill#: " << id << "  |  Order#: " << order->id << "\n";
        cout << "  -----------------------------------------\n";
        for (auto& li : order->lineItems) {
            cout << "  " << li.productName << " x" << li.quantity
                 << " @ Rs." << li.unitPrice
                 << " = Rs." << li.lineTotal << endl;
        }
        cout << "  -----------------------------------------\n";
        cout << "  Subtotal :  Rs." << order->subtotal << endl;
        if (order->discount > 0) {
            cout << "  Discount :  -Rs." << order->discount;
            if (!order->couponUsed.empty())
                cout << " (" << order->couponUsed << ")";
            cout << endl;
        }
        cout << "  GST (18%):  Rs." << order->gst << endl;
        cout << "  -----------------------------------------\n";
        cout << "  TOTAL    :  Rs." << order->total << endl;
        cout << "  Paid via :  " << order->paymentMode << endl;
        cout << "  =========================================\n\n";
    }
};

// ─────────────────────────────────────────────────────────────────────
//  Inventory Manager
// ─────────────────────────────────────────────────────────────────────

class InventoryManager {
    unordered_map<string, Product*> products;
    unordered_map<string, int> stock;

public:
    void addProduct(Product* p, int qty) {
        products[p->id] = p;
        stock[p->id] += qty;
    }

    void restock(string productId, int qty) {
        stock[productId] += qty;
    }

    bool isAvailable(string productId) {
        return stock.count(productId) && stock[productId] > 0;
    }

    int getStock(string productId) {
        return stock.count(productId) ? stock[productId] : 0;
    }

    void decrementStock(string productId, int qty) {
        stock[productId] -= qty;
    }

    Product* getProduct(string productId) {
        return products.count(productId) ? products[productId] : NULL;
    }

    void displayAvailable() {
        cout << "\n  --- Available Products ---\n";
        for (auto& [id, product] : products) {
            int qty = stock[id];
            if (qty > 0)
                cout << "  [" << id << "] " << product->name
                     << " | Rs." << product->price
                     << " | Stock: " << qty << endl;
        }
        cout << endl;
    }
};

// ─────────────────────────────────────────────────────────────────────
//  Customer
// ─────────────────────────────────────────────────────────────────────

class Customer {
public:
    string id;
    string name;
    Cart* cart;
    vector<Order*> orderHistory;

    Customer(string id, string name) : id(id), name(name) {
        cart = new Cart();
    }
};

// ─────────────────────────────────────────────────────────────────────
//  Checkout Service — orchestrates the entire checkout flow
// ─────────────────────────────────────────────────────────────────────

class CheckoutService {
    InventoryManager* inventory;
    unordered_map<string, Coupon*> couponStore;
    int orderCounter = 0;
    int billCounter = 0;

    static constexpr double GST_RATE = 0.18;

public:
    CheckoutService(InventoryManager* inventory) : inventory(inventory) {}

    void registerCoupon(Coupon* coupon) {
        couponStore[coupon->code] = coupon;
    }

    Bill* checkout(Customer* customer, PaymentStrategy* payment, string couponCode = "") {
        Cart* cart = customer->cart;
        if (cart->isEmpty()) {
            cout << "  [Checkout] Cart is empty. Nothing to checkout.\n";
            return NULL;
        }

        // Step 1: Verify stock for all items
        for (auto& [product, qty] : cart->getItems()) {
            if (inventory->getStock(product->id) < qty) {
                cout << "  [Checkout] Insufficient stock for " << product->name
                     << " (need " << qty << ", have "
                     << inventory->getStock(product->id) << ")\n";
                return NULL;
            }
        }

        // Step 2: Calculate subtotal
        double subtotal = 0;
        for (auto& [product, qty] : cart->getItems()) {
            subtotal += product->price * qty;
        }

        // Step 3: Apply coupon if provided
        double discountAmount = 0;
        string couponUsed = "";
        if (!couponCode.empty()) {
            if (couponStore.find(couponCode) == couponStore.end()) {
                cout << "  [Checkout] Invalid coupon: " << couponCode << endl;
                return NULL;
            }
            Coupon* coupon = couponStore[couponCode];
            double afterDiscount = coupon->strategy->applyDiscount(subtotal);
            discountAmount = subtotal - afterDiscount;
            couponUsed = couponCode + " (" + coupon->strategy->describe() + ")";
            cout << "  [Checkout] Coupon applied: " << coupon->strategy->describe()
                 << " | Saved Rs." << discountAmount << endl;
        }

        double afterDiscount = subtotal - discountAmount;
        double gst = afterDiscount * GST_RATE;
        double total = afterDiscount + gst;

        cout << "  [Checkout] Total: Rs." << total
             << " (Subtotal: " << subtotal
             << " - Discount: " << discountAmount
             << " + GST: " << gst << ")\n";

        // Step 4: Process payment
        bool paid = payment->pay(total);
        if (!paid) {
            cout << "  [Checkout] Payment failed. Aborting.\n";
            return NULL;
        }

        // Step 5: Create order with price snapshots
        string orderId = "ORD-" + to_string(++orderCounter);
        Order* order = new Order(orderId);
        order->subtotal = subtotal;
        order->discount = discountAmount;
        order->couponUsed = couponUsed;
        order->gst = gst;
        order->total = total;
        order->paymentMode = payment->getName();

        for (auto& [product, qty] : cart->getItems()) {
            OrderLineItem li;
            li.productName = product->name;
            li.quantity = qty;
            li.unitPrice = product->price;
            li.lineTotal = product->price * qty;
            order->addLineItem(li);
        }

        // Step 6: Decrement inventory
        for (auto& [product, qty] : cart->getItems()) {
            inventory->decrementStock(product->id, qty);
        }

        // Step 7: Generate bill
        string billId = "BILL-" + to_string(++billCounter);
        Bill* bill = new Bill(billId, order);

        // Step 8: Finalize — add to customer history, clear cart
        customer->orderHistory.push_back(order);
        cart->clear();

        cout << "  [Checkout] Order " << orderId << " completed.\n";
        return bill;
    }
};

// ─────────────────────────────────────────────────────────────────────
//  Grocery Store — facade
// ─────────────────────────────────────────────────────────────────────

class GroceryStore {
    string name;
    vector<Category*> categories;
    InventoryManager* inventory;
    CheckoutService* checkoutService;
    unordered_map<string, Customer*> customers;

public:
    GroceryStore(string name) : name(name) {
        inventory = new InventoryManager();
        checkoutService = new CheckoutService(inventory);
    }

    // --- Staff operations ---

    Category* addCategory(string id, string name) {
        Category* cat = new Category(id, name);
        categories.push_back(cat);
        return cat;
    }

    Product* addProduct(string id, string name, double price, Category* category, int stock) {
        Product* p = new Product(id, name, price, category);
        category->addProduct(p);
        inventory->addProduct(p, stock);
        return p;
    }

    void restockProduct(string productId, int qty) {
        inventory->restock(productId, qty);
    }

    void registerCoupon(Coupon* coupon) {
        checkoutService->registerCoupon(coupon);
    }

    // --- Customer operations ---

    Customer* registerCustomer(string id, string name) {
        Customer* c = new Customer(id, name);
        customers[id] = c;
        return c;
    }

    void browseStore() {
        cout << "\n  ===== " << name << " =====\n";
        for (auto* cat : categories) {
            cout << "\n  [" << cat->name << "]\n";
            for (auto* p : cat->products) {
                int stock = inventory->getStock(p->id);
                if (stock > 0)
                    cout << "    " << p->id << " | " << p->name
                         << " | Rs." << p->price
                         << " | Stock: " << stock << endl;
            }
        }
        cout << endl;
    }

    void addToCart(Customer* customer, Product* product, int qty) {
        if (!inventory->isAvailable(product->id)) {
            cout << "  " << product->name << " is out of stock.\n";
            return;
        }
        customer->cart->addProduct(product, qty);
    }

    void removeFromCart(Customer* customer, Product* product, int qty) {
        customer->cart->removeProduct(product, qty);
    }

    void viewCart(Customer* customer) {
        customer->cart->display();
    }

    Bill* checkout(Customer* customer, PaymentStrategy* payment, string couponCode = "") {
        return checkoutService->checkout(customer, payment, couponCode);
    }
};

// ─────────────────────────────────────────────────────────────────────
//  Demo
// ─────────────────────────────────────────────────────────────────────

int main() {
    GroceryStore store("FreshMart");

    // --- Staff: set up categories and products ---
    cout << "=== Store Setup ===\n";
    Category* fruits    = store.addCategory("C1", "Fruits");
    Category* dairy     = store.addCategory("C2", "Dairy");
    Category* snacks    = store.addCategory("C3", "Snacks");
    Category* beverages = store.addCategory("C4", "Beverages");

    Product* apple   = store.addProduct("P1", "Apple (1kg)",    150, fruits, 20);
    Product* banana  = store.addProduct("P2", "Banana (dozen)", 60,  fruits, 30);
    Product* milk    = store.addProduct("P3", "Milk (1L)",      55,  dairy, 50);
    Product* cheese  = store.addProduct("P4", "Cheese (200g)",  120, dairy, 15);
    Product* chips   = store.addProduct("P5", "Chips",          30,  snacks, 40);
    Product* cookies = store.addProduct("P6", "Cookies",        45,  snacks, 25);
    Product* juice   = store.addProduct("P7", "Orange Juice",   90,  beverages, 20);
    Product* cola    = store.addProduct("P8", "Cola",           40,  beverages, 35);

    // --- Staff: register coupons ---
    store.registerCoupon(new Coupon("SAVE10", new PercentageDiscount(10)));
    store.registerCoupon(new Coupon("FLAT50", new FlatDiscount(50)));
    store.registerCoupon(new Coupon("MEGA20", new CappedPercentDiscount(20, 200)));

    // --- Browse store ---
    store.browseStore();

    // --- Customer 1: shops with a percentage coupon ---
    cout << "=== Customer 1: Rishabh ===\n";
    Customer* rishabh = store.registerCustomer("CUST1", "Rishabh");

    store.addToCart(rishabh, apple, 2);
    store.addToCart(rishabh, milk, 3);
    store.addToCart(rishabh, chips, 5);
    store.addToCart(rishabh, juice, 2);
    store.viewCart(rishabh);

    UpiPayment upi("rishabh@upi");
    Bill* bill1 = store.checkout(rishabh, &upi, "SAVE10");
    if (bill1) bill1->print();

    // --- Customer 2: shops with flat discount ---
    cout << "=== Customer 2: Priya ===\n";
    Customer* priya = store.registerCustomer("CUST2", "Priya");

    store.addToCart(priya, banana, 2);
    store.addToCart(priya, cheese, 1);
    store.addToCart(priya, cookies, 3);
    store.addToCart(priya, cola, 4);
    store.viewCart(priya);

    CashPayment cash;
    Bill* bill2 = store.checkout(priya, &cash, "FLAT50");
    if (bill2) bill2->print();

    // --- Customer 3: shops without coupon, pays by card ---
    cout << "=== Customer 3: Amit ===\n";
    Customer* amit = store.registerCustomer("CUST3", "Amit");

    store.addToCart(amit, milk, 1);
    store.addToCart(amit, cola, 2);
    store.viewCart(amit);

    CardPayment card("4111111111111234");
    Bill* bill3 = store.checkout(amit, &card);
    if (bill3) bill3->print();

    // --- Verify inventory updated ---
    cout << "=== Inventory After All Purchases ===\n";
    store.browseStore();

    return 0;
}
