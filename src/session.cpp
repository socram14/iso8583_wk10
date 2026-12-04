#include "session.hpp"
#include "logger.hpp"
#include "iso8583_parser.hpp"
#include <stdexcept>
#include <string>
#include <algorithm>
#include <unistd.h>
#include <cstdlib>
#include <optional>

#include <cstdint>
#include <ctime>
#include <iomanip>
#include <sstream>

namespace payment_gateway {
    namespace {
    enum class MessageKind {
        request,
        response,
        ignored
    };

    struct BusinessOperation {
        std::string stan;
        std::string rrn;
        std::string transaction_date;
        std::string operation;

        std::optional<std::string> cardholder_ref;
        std::optional<std::string> merchant_ref;
        std::optional<std::int64_t> amount_minor;
        std::optional<std::string> currency;
        std::optional<std::string> outcome_code;
    };

    struct BusinessResponse {
        std::string stan;
        std::string rrn;
        std::string transaction_date;
        std::string operation;
        std::string outcome_code;
    };

    MessageKind classify_mti(const std::string& mti) {
        if (mti == "0100" ||
            mti == "0200" ||
            mti == "0220" ||
            mti == "0420") {
            return MessageKind::request;
        }

        if (mti == "0110" ||
            mti == "0210" ||
            mti == "0230" ||
            mti == "0430") {
            return MessageKind::response;
        }

        return MessageKind::ignored;
    }

    std::int64_t amount_to_minor_units(const std::string& amount) {
        if (amount.size() != 12) {
            throw std::invalid_argument("Invalid DE4 length");
        }

        std::int64_t result = 0;
        for (char digit : amount) {
            if (digit < '0' || digit > '9') {
                throw std::invalid_argument("Invalid DE4 digit");
            }

            result = result * 10 + (digit - '0');
        }

        return result;
    }

    std::string transaction_date_to_utc(const std::string& mmdd) {
        if (mmdd.size() != 4) {
            throw std::invalid_argument("Invalid transaction date");
        }

        const std::time_t now = std::time(nullptr);

        std::tm utc_time{};
        if (gmtime_r(&now, &utc_time) == nullptr) {
            throw std::runtime_error("Unable to obtain UTC date");
        }

        std::ostringstream result;
        result << std::setfill('0')
            << std::setw(4) << utc_time.tm_year + 1900 << "-"
            << mmdd.substr(0, 2) << "-"
            << mmdd.substr(2, 2);

        return result.str();
    }

    std::string right_trim(const std::string& value) {
        const auto last = value.find_last_not_of(' ');

        if (last == std::string::npos) {
            return "";
        }

        return value.substr(0, last + 1);
    }

    BusinessOperation extract_business_operation(const ParsedMessage& message, const std::string& mti) {
        // Validate mandatory fields
        if (!message.present[3] ||
            !message.present[11] ||
            !message.present[13] ||
            !message.present[37]) {
            throw std::invalid_argument("Missing mandatory business fields");
        }

        BusinessOperation operation;

        operation.stan = message.fields[11];
        operation.rrn = message.fields[37];
        operation.transaction_date = transaction_date_to_utc(message.fields[13]);
        operation.operation = message.fields[3];
        if (mti == "0100") {
            operation.operation = "AUTHORIZATION";
        } else if (mti == "0200") {
            operation.operation = "FINANCIAL";
        } else if (mti == "0220") {
            operation.operation = "ADVICE";
        } else if (mti == "0420") {
            operation.operation = "REVERSAL";
        }

        // Optional fields
        if (message.present[4]) {
            operation.amount_minor =amount_to_minor_units(message.fields[4]);
        }

        if (message.present[42]) {
            operation.merchant_ref = right_trim(message.fields[42]);
        }

        if (message.present[49]) {
            operation.currency = message.fields[49];
        }

        return operation;
    }

    void bind_business_operation(
        Statement& statement,
        const BusinessOperation& operation) {

        constexpr int cardholder_ref_index = 4;
        constexpr int merchant_ref_index = 5;
        constexpr int amount_minor_index = 7;
        constexpr int currency_index = 8;

        statement.bind(":stan", operation.stan);
        statement.bind(":rrn", operation.rrn);
        statement.bind(":transaction_date", operation.transaction_date);
        statement.bind(":operation", operation.operation);

        if (operation.cardholder_ref) {
            statement.bind(":cardholder_ref", *operation.cardholder_ref);
        } else {
            statement.bind_null(cardholder_ref_index);
        }

        if (operation.merchant_ref) {
            statement.bind(":merchant_ref", *operation.merchant_ref);
        } else {
            statement.bind_null(merchant_ref_index);
        }

        if (operation.amount_minor) {
            statement.bind(":amount_minor", *operation.amount_minor);
        } else {
            statement.bind_null(amount_minor_index);
        }

        if (operation.currency) {
            statement.bind(":currency", *operation.currency);
        } else {
            statement.bind_null(currency_index);
        }
    }

    std::int64_t insert_business_operation( Database& database, const BusinessOperation& operation) {
        auto statement = database.prepare(R"(
            INSERT INTO transactions (
                stan,
                rrn,
                transaction_date,
                cardholder_ref,
                merchant_ref,
                operation,
                amount_minor,
                currency,
                status,
                created_at
            )
            SELECT
                :stan,
                :rrn,
                :transaction_date,
                :cardholder_ref,
                :merchant_ref,
                :operation,
                :amount_minor,
                :currency,
                'PENDING',
                strftime('%Y-%m-%dT%H:%M:%SZ', 'now')
            WHERE NOT EXISTS (
                SELECT 1
                FROM transactions
                WHERE stan = :stan
                AND rrn = :rrn
                AND transaction_date = :transaction_date
                AND operation = :operation
                AND cardholder_ref IS :cardholder_ref
                AND merchant_ref IS :merchant_ref
                AND amount_minor IS :amount_minor
                AND currency IS :currency
            )
        )");

        bind_business_operation(statement, operation);

        statement.step();

        if (database.changes() == 1) {
            return database.last_insert_id();
        }

        // La operación ya existía: recuperamos su ID.
        auto existing = database.prepare(R"(
            SELECT id
            FROM transactions
            WHERE stan = :stan
            AND rrn = :rrn
            AND transaction_date = :transaction_date
            AND operation = :operation
            AND cardholder_ref IS :cardholder_ref
            AND merchant_ref IS :merchant_ref
            AND amount_minor IS :amount_minor
            AND currency IS :currency
            ORDER BY id DESC
            LIMIT 1
        )");

        bind_business_operation(existing, operation);

        if (!existing.step()) {
            throw DatabaseError("Existing transaction not found after duplicate detection");
        }

        return existing.column_int64(0);
    }

    BusinessResponse extract_business_response(
        const ParsedMessage& message) {

        if (!message.present[11] ||
            !message.present[13] ||
            !message.present[37] ||
            !message.present[39]) {

            throw std::invalid_argument(
                "Missing mandatory response fields");
        }

        BusinessResponse response;

        //response.operation = message.fields[3];
        response.stan = message.fields[11];
        response.transaction_date = transaction_date_to_utc(message.fields[13]);
        response.rrn = message.fields[37];
        response.outcome_code = message.fields[39];

        return response;
    }

    bool update_business_operation(
        Database& database,
        const BusinessResponse& response) {
            const std::string status = response.outcome_code == "00" ? "APPROVED" : "DECLINED";

        auto statement = database.prepare(R"(
            UPDATE transactions
            SET
                outcome_code = :outcome_code,
                status = :status,
                completed_at = strftime('%Y-%m-%dT%H:%M:%SZ', 'now')
            WHERE id = (
                SELECT id
                FROM transactions
                WHERE stan = :stan
                AND rrn = :rrn
                AND transaction_date = :transaction_date
                AND status = 'PENDING'
                ORDER BY id DESC
                LIMIT 1
            )
        )");


        statement.bind(":outcome_code", response.outcome_code);
        statement.bind(":status", status);
        statement.bind(":stan", response.stan);
        statement.bind(":rrn", response.rrn);
        statement.bind(":transaction_date", response.transaction_date);

        statement.step();

        return database.changes() == 1;
    }

    }
void Session::observe_frames(std::string& pending,const char* data,std::size_t size,const char* direction) {
    constexpr std::size_t header_size=2;
    constexpr std::size_t max_frame_size=65535;
    pending.append(data,size);
    static const Iso8583Parser parser{};
    while(pending.size()>=header_size) {
        const auto b0=static_cast<unsigned char>(pending[0]);
        const auto b1=static_cast<unsigned char>(pending[1]);
        const std::size_t length=(static_cast<std::size_t>(b0)<<8U)|b1;
        if(length==0 || length>max_frame_size){log(std::string(direction)+" invalid frame length");pending.clear();return;}
        if(pending.size()-header_size<length)return;
        const std::string payload=pending.substr(header_size,length);
        try {
            const auto message=parser.parse(payload);
            // DAY 4 TODO: persist request/response business data here.
            // Read ISO8583_DB_PATH (same file across workers), own a per-worker
            // Database, and correlate by STAN + RRN + transaction_date.
            // Never block forwarding on SQLite failure or log sensitive fields.
            const MessageKind kind = classify_mti(message.mti);
            if (kind == MessageKind::request) {
                try {
                    const BusinessOperation operation =
                        extract_business_operation(message,message.mti);

                    if (database_) {
                        try {
                            const std::int64_t id =
                                insert_business_operation(*database_, operation);

                            log(std::string(direction) + " Transaction persisted or already exists, id=" + std::to_string(id));

                        } catch (const std::exception&) {
                            log(std::string(direction) + " SQLite INSERT failed; forwarding continues");
                        }
                    }

                } catch (const std::invalid_argument& error) {
                    log(std::string(direction) + " Business operation extraction failed: " + error.what());
                }
            }
            else if (kind == MessageKind::response) {
                try {
                    const BusinessResponse response =
                        extract_business_response(message);

                    if (database_) {
                        try {
                            const bool updated =
                                update_business_operation(*database_, response);

                            if (updated) {
                                log(std::string(direction) + " Transaction updated successfully");
                            } else {
                                log(std::string(direction) + " No matching PENDING transaction found");
                            }

                        } catch (const std::exception&) {
                            log(std::string(direction) + " SQLite UPDATE failed; forwarding continues");
                        }
                    }

                } catch (const std::invalid_argument& error) {
                    log(std::string(direction) + " Business response extraction failed: " + error.what());
                }
            }
            else {
                log(std::string(direction) + " ISO8583 non-financial or unsupported MTI=" + message.mti);
            }

            const auto count=std::count(message.present.begin(),message.present.end(),true);
            log(std::string(direction)+" ISO8583 MTI="+message.mti+" fields="+std::to_string(count));
            

        } catch(const ParseError& error) {log(std::string(direction)+" unparsed ISO8583 frame: "+error.what());}
        pending.erase(0,header_size+length);
    }
}
Session::Session(asio::io_context& io,tcp::endpoint destination)
    : client_(io),authorizer_(io),destination_(destination) {
        const char* db_path = std::getenv("ISO8583_DB_PATH");
        if (db_path == nullptr || *db_path == '\0') {
            log("SQLite persistence disabled: ISO8583_DB_PATH is not configured");
            return;
        }

        try {
            database_ = std::make_unique<Database>(db_path);
        } catch (const std::exception&) {
            log("SQLite initialization failed; persistence disabled");
        }
    }
tcp::socket& Session::client(){return client_;}
void Session::start() {
    boost::system::error_code error;
    authorizer_.connect(destination_,error);
    if(error){log("Authorizer connection failed: "+error.message());stop();return;}
    read_client();read_authorizer();
}
void Session::read_client() {
    auto self=shared_from_this();
    client_.async_read_some(asio::buffer(to_authorizer_),[self](const boost::system::error_code& error,std::size_t bytes){
        if(self->stopped_)return;
        if(error==asio::error::eof){self->client_eof_=true;self->half_close(self->authorizer_);self->finish_if_done();}
        else if(error){self->stop();}
        else {
            self->observe_frames(self->pending_requests_,self->to_authorizer_.data(),bytes,"request");
            asio::async_write(self->authorizer_,asio::buffer(self->to_authorizer_.data(),bytes),[self](const boost::system::error_code& write_error,std::size_t){
                if(write_error)self->stop();
                else if(!self->stopped_)self->read_client();
            });
        }
    });
}
void Session::read_authorizer() {
    auto self=shared_from_this();
    authorizer_.async_read_some(asio::buffer(to_client_),[self](const boost::system::error_code& error,std::size_t bytes){
        if(self->stopped_)return;
        if(error==asio::error::eof){self->authorizer_eof_=true;self->half_close(self->client_);self->finish_if_done();}
        else if(error){self->stop();}
        else {
            self->observe_frames(self->pending_responses_,self->to_client_.data(),bytes,"response");
            asio::async_write(self->client_,asio::buffer(self->to_client_.data(),bytes),[self](const boost::system::error_code& write_error,std::size_t){
                if(write_error)self->stop();
                else if(!self->stopped_)self->read_authorizer();
            });
        }
    });
}
void Session::half_close(tcp::socket& socket) {
    boost::system::error_code ignored;
    socket.shutdown(tcp::socket::shutdown_send,ignored);
}
void Session::finish_if_done(){if(client_eof_ && authorizer_eof_)stop();}
void Session::stop(){
    if(stopped_)return;
    stopped_=true;
    boost::system::error_code ignored;
    client_.close(ignored);
    authorizer_.close(ignored);
}
void serve_client(tcp::socket::native_handle_type fd,tcp::endpoint destination){
    try {
        asio::io_context io;
        auto session=std::make_shared<Session>(io,destination);
        boost::system::error_code error;
        session->client().assign(tcp::v4(),fd,error);
        if(error){::close(fd);throw std::runtime_error("Socket assignment: "+error.message());}
        session->start();io.run();
    }catch(const std::exception& error){log(std::string("Session failure: ")+error.what());}
}
}
