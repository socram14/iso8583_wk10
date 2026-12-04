#include "database.hpp"
#include "logger.hpp"

#include <utility>
#include <limits>

namespace payment_gateway {

//Constructor
Database::Database(const std::string& filename) {
    // TODO: sqlite3_open_v2(), busy_timeout, connection failure cleanup. 
    // A connection must belong to one worker. Initialize WAL once for file DB.
    int rv = sqlite3_open_v2(filename.c_str(),&db_,SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
    //Connection unsuccessful
    if(rv != SQLITE_OK) {
        //read sqlite error
        std::string error = db_ ? sqlite3_errmsg(db_) : "Unknown SQLite error";
        if(db_ != nullptr) sqlite3_close(db_);
        db_ = nullptr;
        throw DatabaseError("Error while connectiont to databse: " + error);
    } 
    //Connection successful and configure timeout reusng rv vairable
    
    rv = sqlite3_busy_timeout(db_,5000);
    //Error while configuring
    if(rv != SQLITE_OK) {
        //read sqlite error
        std::string error = sqlite3_errmsg(db_);
        if(db_ != nullptr) sqlite3_close(db_);
        db_ = nullptr;
        throw DatabaseError("Error while configuring database timeout: " + error);
    } 
    try {
        execute_trusted("PRAGMA foreign_keys = ON;");
    }
    catch (...) {
        sqlite3_close(db_);
        db_ = nullptr;
        throw;
    }
}

//Destructor
Database::~Database() noexcept {
    // TODO: close the owned connection; ensure all statements finalized 
    //Check connections is different to null
    if (db_ != nullptr) {
        int rc = sqlite3_close(db_);

        if (rc != SQLITE_OK) {
            try {
                log("Failed to close SQLite database connection");
            }
            catch (...) {
                // The destructor must not throw.
            }
        }

        db_ = nullptr;
    }
}

//Prepare statements
Statement Database::prepare(const std::string& sql) {
    // TODO: sqlite3_prepare_v2; reject trailing SQL beyond one statement.
    if(db_ == nullptr) throw DatabaseError("There is no Database to work");
    if(sql.size() > std::numeric_limits<int>::max()) throw DatabaseError("Query length larger than allowed");
    sqlite3_stmt* stmt = nullptr;
    const char* tail = nullptr;

    int rc = sqlite3_prepare_v2(db_,sql.c_str(),static_cast<int>(sql.size()),&stmt,&tail);
    if(rc != SQLITE_OK) {
        if (stmt != nullptr)
        sqlite3_finalize(stmt); 
        throw DatabaseError("Error preparing SQL statement");
    }
    if (stmt == nullptr) throw DatabaseError("SQL query is empty");
    if (tail == nullptr) {
        sqlite3_finalize(stmt);
        throw DatabaseError("Invalid SQL tail");
    }
    
    sqlite3_stmt* extra_stmt = nullptr;//Catch anothe sql sentence if exists
    int extra_rc = sqlite3_prepare_v2(db_, tail, -1, &extra_stmt, nullptr);
    if (extra_rc != SQLITE_OK) {
        if (extra_stmt != nullptr) sqlite3_finalize(extra_stmt);

        sqlite3_finalize(stmt);
        throw DatabaseError("Error checking trailing SQL");
    }
    if (extra_stmt != nullptr) {
        sqlite3_finalize(extra_stmt);
        sqlite3_finalize(stmt);
        throw DatabaseError("Multiple SQL statements are not allowed");
    }

    return Statement(stmt);
}

//Execute checked statements
void Database::execute_trusted(const std::string& sql) {
    // TODO: sqlite3_exec; for fixed, application-controlled SQL only.
    if(db_ == nullptr) throw DatabaseError("There is no Database to work");
    char* error_message = nullptr;
    int rc = sqlite3_exec(db_,sql.c_str(),nullptr,nullptr,&error_message);
    if(rc != SQLITE_OK) {
        std::string error = (error_message != nullptr) ? error_message : "Unknown error";
        sqlite3_free(error_message);
        throw DatabaseError("Error while executing sentence: " + error);
    }
    sqlite3_free(error_message); //Let the pointer free 
}

Transaction Database::begin_transaction() {
    // TODO: BEGIN IMMEDIATE; construct a rollback-on-destruction guard.
    if(db_ == nullptr) throw DatabaseError("There is no Database to work");
    execute_trusted("BEGIN IMMEDIATE;");
    return Transaction(*this);
}

std::int64_t Database::last_insert_id() const {
    // TODO: sqlite3_last_insert_rowid.
    if(db_ == nullptr) throw DatabaseError("There is no Database to work");
    return sqlite3_last_insert_rowid(db_);
}

int Database::changes() const {
    // TODO: sqlite3_changes.
    if(db_ == nullptr) throw DatabaseError("There is no Database to work");
    return sqlite3_changes(db_);
}

//Constructor statement
Statement::Statement(sqlite3_stmt* statement) noexcept : statement_(statement) {}
//Destructor statement
Statement::~Statement() noexcept { 
    // TODO: sqlite3_finalize(statement_). Must not throw.
    if (statement_ != nullptr) { //Statement is not null
        sqlite3_finalize(statement_); //Finalize the statement
        statement_ = nullptr; //make it null 
    }
}
Statement::Statement(Statement&& other) noexcept : statement_(other.statement_) {
    other.statement_ = nullptr;
}
Statement& Statement::operator=(Statement&& other) noexcept {
    // TODO: finalize currently owned statement before taking other's pointer.
    if (this != &other) { 
        if (statement_ != nullptr) { //check if the current statement is not null
            sqlite3_finalize(statement_); //Finalize current statement before moving the pointer
        }
        statement_ = other.statement_; 
        other.statement_ = nullptr; 
    }
    return *this;
}
void Statement::bind(int index, std::int64_t value) {
    // TODO: sqlite3_bind_int64; validate index and return code.
    if (statement_ == nullptr) throw DatabaseError("Invalid statement");
    if (index < 1 || index > sqlite3_bind_parameter_count(statement_)) throw DatabaseError("Invalid parameter index");
    if(sqlite3_bind_int64(statement_, index, value) != SQLITE_OK) throw DatabaseError("Error binding integer value");
}
void Statement::bind(int index, std::string_view value) {
    // TODO: sqlite3_bind_text(..., SQLITE_TRANSIENT), length check.
    if (statement_ == nullptr) throw DatabaseError("Invalid statement");
    if (index < 1 || index > sqlite3_bind_parameter_count(statement_)) throw DatabaseError("Invalid parameter index");
    if (value.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))throw DatabaseError("Text value is too long");
    if(sqlite3_bind_text(statement_, index, value.data(),
                  static_cast<int>(value.size()), SQLITE_TRANSIENT) != SQLITE_OK) throw DatabaseError("Error binding string value");
}
void Statement::bind_null(int index) {
    // TODO: sqlite3_bind_null.
    if (statement_ == nullptr) throw DatabaseError("Invalid statement");
    if (index < 1 || index > sqlite3_bind_parameter_count(statement_)) throw DatabaseError("Invalid parameter index");
    if(sqlite3_bind_null(statement_,index) != SQLITE_OK) throw DatabaseError("Error biding a NULL value");
}
void Statement::bind(std::string_view name, std::int64_t value) {
    // TODO: sqlite3_bind_parameter_index; reuse typed positional overload.
    if (statement_ == nullptr) throw DatabaseError("Invalid statement");
    std::string parameter_name(name);
    int index = sqlite3_bind_parameter_index(statement_, parameter_name.c_str());
    if (index == 0)throw DatabaseError("Invalid parameter name");
    bind(index, value);
}
void Statement::bind(std::string_view name, std::string_view value) {
    // TODO: sqlite3_bind_parameter_index; reuse typed positional overload.
    if (statement_ == nullptr) throw DatabaseError("Invalid statement");
    std::string parameter_name(name);
    int index = sqlite3_bind_parameter_index(statement_, parameter_name.c_str());
    if (index == 0)throw DatabaseError("Invalid parameter name");
    bind(index,value);
}
bool Statement::step() {
    // TODO: sqlite3_step: SQLITE_ROW/SQLITE_DONE/errors.
    if (statement_ == nullptr) throw DatabaseError("Invalid statement");
    int result = sqlite3_step(statement_);
    if (result == SQLITE_ROW) return true;
    if (result == SQLITE_DONE) return false;

    throw DatabaseError("Error executing statement");
}
std::int64_t Statement::column_int64(int column) const {
    if (statement_ == nullptr) throw DatabaseError("Invalid statement");
    if (column < 0 || column >= sqlite3_column_count(statement_)) throw DatabaseError("Invalid column index");

    return sqlite3_column_int64(statement_, column);
}
std::string Statement::column_text(int column) const {
    if (statement_ == nullptr) throw DatabaseError("Invalid statement");
    if (column < 0 || column >= sqlite3_column_count(statement_)) throw DatabaseError("Invalid column index");

    const unsigned char* text = sqlite3_column_text(statement_, column);
    return (text == nullptr) ? "" : reinterpret_cast<const char*>(text);
}
bool Statement::column_is_null(int column) const {
    if (statement_ == nullptr) throw DatabaseError("Invalid statement");
    if (column < 0 || column >= sqlite3_column_count(statement_)) throw DatabaseError("Invalid column index");

    return sqlite3_column_type(statement_, column) == SQLITE_NULL;
}
void Statement::reset() {
    // TODO: sqlite3_reset + sqlite3_clear_bindings; check errors.
    if (statement_ == nullptr) throw DatabaseError("Invalid statement");

    int reset_result = sqlite3_reset(statement_);
    int clear_result = sqlite3_clear_bindings(statement_);

    if (reset_result != SQLITE_OK)
        throw DatabaseError("Error resetting statement");

    if (clear_result != SQLITE_OK)
        throw DatabaseError("Error clearing statement bindings");
}

Transaction::Transaction(Database& database) : database_(&database), active_(true) {}
Transaction::~Transaction() noexcept {
    // TODO: ROLLBACK if active_ (must not throw; log safely if necessary).
    if(active_ && database_ != nullptr) {
        try{//Database operation that might fail
            rollback();
        }
        catch (...) {//Catches any exception
            try{
                log("Failed to ROLLBACK transacion during destruction");
            }
            catch(...){
                //Error trying to make the log
            }
        }
    }
}
Transaction::Transaction(Transaction&& other) noexcept
    : database_(other.database_), active_(other.active_) {
    other.database_ = nullptr; other.active_ = false;
}
Transaction& Transaction::operator=(Transaction&& other) noexcept {
    // TODO: rollback own active transaction before taking ownership.
    if (this != &other) {
        if(active_ && database_ != nullptr) {
            try{//Database operation that might fail
                rollback();//to check if this is wrong or leave database_->execute_trusted("COMMIT;");
            }
            catch (...) {//Catches any exception
                try{
                    log("Failed to ROLLBACK transaction during move assignment");
                }
                catch(...){
                    //Error trying to make the log
                }
            }
        }
        database_ = other.database_; 
        active_ = other.active_;
        other.database_ = nullptr; 
        other.active_ = false;
    }
    return *this;
}
void Transaction::commit() {
    // TODO: COMMIT; mark inactive only after successful commit.
    if(!active_ || database_ == nullptr) throw DatabaseError("Fail to COMMIT, databse is null or is not active");
    database_->execute_trusted("COMMIT;");
    active_ = false;
}
void Transaction::rollback() {
    // TODO: ROLLBACK; mark inactive after successful rollback.
    if(!active_ || database_ == nullptr) throw DatabaseError("Fail to ROLLBACK, databse is null or is not active");
    database_->execute_trusted("ROLLBACK;");
    active_ = false;
}

} // namespace payment_gateway
