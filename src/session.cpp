#include "session.hpp"
#include "logger.hpp"
#include "iso8583_parser.hpp"
#include <stdexcept>
#include <string>
#include <algorithm>
#include <unistd.h>
#include <ctime>
#include <cstdlib>
#include <cstdint>
#include <memory>
#include <string_view>
#include <utility>

namespace payment_gateway {
namespace {
struct ValidationResult {
    bool valid = false;
    bool technical_error = false;
    std::string response_code;
};
std::string now_utc() {
    const auto t=std::time(nullptr);
    std::tm tm{};
    gmtime_r(&t,&tm);
    char buffer[32];
    std::strftime(buffer,sizeof(buffer),"%Y-%m-%dT%H:%M:%SZ",&tm);
    return buffer;
}
std::string transaction_date(const std::string& mmdd) {
    if(mmdd.size()!=4 || mmdd.find_first_not_of("0123456789")!=std::string::npos)
        throw DatabaseError("invalid transaction date");
    const int mm=std::stoi(mmdd.substr(0,2)),dd=std::stoi(mmdd.substr(2,2));
    if(mm<1||mm>12||dd<1||dd>31)throw DatabaseError("invalid transaction date");
    std::time_t current=std::time(nullptr);
    std::tm now{};gmtime_r(&current,&now);
    std::tm candidate=now;
    candidate.tm_mon=mm-1;candidate.tm_mday=dd;
    candidate.tm_hour=12;candidate.tm_min=0;candidate.tm_sec=0;
    candidate.tm_isdst=0;
    std::time_t timestamp=timegm(&candidate);
    if(timestamp>current+15552000) candidate.tm_year-=1;
    else if(timestamp<current-15552000)candidate.tm_year+=1;
    candidate.tm_hour=12;
    timestamp=timegm(&candidate);
    std::tm checked{};gmtime_r(&timestamp,&checked);
    if(checked.tm_mon!=mm-1||checked.tm_mday!=dd)throw DatabaseError("invalid transaction date");
    char result[11];std::strftime(result,sizeof(result),"%Y-%m-%d",&checked);
    return result;
}
std::string right_trim(std::string v) {
    while(!v.empty() && v.back()==' ')v.pop_back();
    return v;
}
bool pan_valid(const std::string& pan) {
    if (pan.size() < 12 || pan.size() > 19) return false;

    for (char c : pan) {
        if (c < '0' || c > '9') return false;
    }

    return true;
}
bool luhn_valid(const std::string& pan) {
    int sum = 0;
    bool double_it = false;

    for (std::size_t i = pan.size(); i-- > 0;) {
        const char c = pan[i];

        if (c < '0' || c > '9')return false;

        int digit = c - '0';
        if (double_it) {
            digit *= 2;
            if (digit > 9)digit -= 9;
        }

        sum += digit;
        double_it = !double_it;
    }

    return sum % 10 == 0;
}
bool amount_valid(const std::string& amount) {
    if (amount.size() != 12) return false;

    for (char c : amount) {
        if (c < '0' || c > '9') return false;
    }

    return true;
}
bool merchant_authorized(Database& database,const std::string& merchant) {
    auto query = database.prepare(
        "SELECT 1 "
        "FROM authorized_merchants "
        "WHERE merchant_ref = :merchant "
        "LIMIT 1"
    );

    query.bind(
        ":merchant",
        std::string_view(merchant)
    );

    return query.step();
}
ValidationResult validate_request(const ParsedMessage& message,Database* database) {
    // Only authorization and financial requests are validated
    if (message.mti != "0100" && message.mti != "0200")  return {true, false, ""};

    // Required fields must exist
    if (!message.present[2] || !message.present[4] || !message.present[42]) return {false, false, "30"};

    // Rule 1: Amount
    if (!amount_valid(message.fields[4])) return {false, false, "30"};
    if(!(message.fields[4] < "000001000000")) return {false, false, "61"};
    
    // Rule 2: Card number
    if (!pan_valid(message.fields[2])) return {false, false, "30"};
    if (!luhn_valid(message.fields[2])) return {false, false, "14"};

    // Rule 3: Merchant
    if (database == nullptr) return {false, true, ""};
    try {
        const std::string merchant = right_trim(message.fields[42]);
        if (!merchant_authorized(*database, merchant)) return {false, false, "03"};
    }
    catch (const DatabaseError& error) {
        log(
            std::string("Merchant lookup failed: ") +
            error.what()
        );

        return {false, true, ""};
    }

    return {true, false, ""};
}
std::string build_local_response(const ParsedMessage& request,const std::string& response_code) {
    ParsedMessage response{};
    // Determine the response MTI.
    if (request.mti == "0100") response.mti = "0110";
    else if (request.mti == "0200") response.mti = "0210";
    else throw ComposeError("Unsupported request MTI");

    // Copy STAN (DE11) 
    if (request.present[11]) {
        response.present[11] = true;
        response.fields[11] = request.fields[11];
    }

    // Copy RRN (DE37)
    if (request.present[37]) {
        response.present[37] = true;
        response.fields[37] = request.fields[37];
    }

    // Copy transaction date (DE13) 
    if (request.present[13]) {
        response.present[13] = true;
        response.fields[13] = request.fields[13];
    }

    // Set response code (DE39)
    response.present[39] = true;
    response.fields[39] = response_code;

    // Compose the ISO8583 payload
    static const Iso8583Parser parser{};

    const std::string payload = parser.compose(response);

    // Validate TCP frame length
    if (payload.empty() || payload.size() > 65535) throw ComposeError("Invalid response payload length");

    // Add the 2-byte TCP length header
    const auto length = static_cast<std::uint16_t>(payload.size());

    std::string frame;
    frame.reserve(2 + payload.size());
    frame.push_back(static_cast<char>((length >> 8U) & 0xFF));
    frame.push_back(static_cast<char>(length & 0xFF));
    frame += payload;

    return frame;
}
}
void Session::record_transaction(const ParsedMessage& msg, const char* direction, const char* status,const char* outcome_code) {
    if(!database_)return;
    static constexpr struct {const char* req;const char* response;const char* op;} types[]={
        {"0100","0110","AUTHORIZATION"},
        {"0200","0210","FINANCIAL"},
        {"0220","0230","ADVICE"},
        {"0420","0430","REVERSAL"}
    };
    const bool is_request=std::string(direction)=="request";
    const char* operation=nullptr;
    for(const auto& type:types){
        if(msg.mti==(is_request?type.req:type.response)) {operation=type.op;break;}
    }
    if(!operation)return;
    if(!msg.present[11]||!msg.present[37]||!msg.present[13])return;
    const std::string& stan=msg.fields[11];
    const std::string& rrn=msg.fields[37];
    const std::string day=transaction_date(msg.fields[13]);
    auto tx=database_->begin_transaction();
    if(is_request){
        auto existing=database_->prepare(
            "SELECT id FROM transactions WHERE stan=:stan AND rrn=:rrn "
            "AND transaction_date=:day AND operation=:operation LIMIT 1");
        existing.bind(":stan",std::string_view(stan));
        existing.bind(":rrn",std::string_view(rrn));
        existing.bind(":day",std::string_view(day));
        existing.bind(":operation",std::string_view(operation));
        if (existing.step()) {
            if (status != nullptr &&
                std::string(status) == "DECLINED") {

                const std::int64_t existing_id =
                    existing.column_int64(0);

                auto update_existing = database_->prepare(
                    "UPDATE transactions "
                    "SET status='DECLINED', "
                    "outcome_code=:code, "
                    "completed_at=:completed "
                    "WHERE id=:id AND status='PENDING'"
                );

                update_existing.bind(
                    ":code",
                    std::string_view(outcome_code)
                );

                const std::string completed = now_utc();

                update_existing.bind(
                    ":completed",
                    std::string_view(completed)
                );

                update_existing.bind(":id", existing_id);

                (void)update_existing.step();
            }

            tx.commit();
            return;
        }
                // Parse DE4 only when it contains exactly 12 digits.
        // Invalid or missing amounts are stored as SQL NULL.
        const bool has_valid_amount =
            msg.present[4] && amount_valid(msg.fields[4]);

        std::int64_t amount = 0;

        if (has_valid_amount) {
            for (char c : msg.fields[4]) {
                amount = amount * 10 + (c - '0');
            }
        }

        const std::string transaction_status =
            status != nullptr ? status : "PENDING";

        auto insert = database_->prepare(
            "INSERT INTO transactions("
            "stan,rrn,transaction_date,cardholder_ref,merchant_ref,"
            "operation,amount_minor,currency,status,outcome_code,"
            "created_at,completed_at"
            ") VALUES("
            ":stan,:rrn,:day,NULL,:merchant,"
            ":op,:amount,:currency,:status,:outcome,"
            ":created,:completed"
            ")"
        );

        insert.bind(":stan", std::string_view(stan));
        insert.bind(":rrn", std::string_view(rrn));
        insert.bind(":day", std::string_view(day));

        if (msg.present[42]) {
            const std::string merchant = right_trim(msg.fields[42]);
            insert.bind(":merchant", std::string_view(merchant));
        } else insert.bind_null(4);

        insert.bind(":op", std::string_view(operation));

        if (has_valid_amount) insert.bind(":amount", amount);
        else insert.bind_null(6);

        insert.bind(":currency",std::string_view(msg.present[49] ? msg.fields[49] : ""));
        insert.bind(":status", std::string_view(transaction_status));
        if (outcome_code != nullptr) insert.bind(":outcome", std::string_view(outcome_code));
        else insert.bind_null(9);

        const std::string received = now_utc();
        insert.bind(":created", std::string_view(received));

        if (transaction_status == "DECLINED") insert.bind(":completed", std::string_view(received));
        else insert.bind_null(11);

        (void)insert.step();
    } else {
        if(!msg.present[39])return;
        auto update=database_->prepare(
            "UPDATE transactions SET status=:status, outcome_code=:code,completed_at=:completed "
            "WHERE id=(SELECT id FROM transactions WHERE stan=:stan AND rrn=:rrn "
            "AND transaction_date=:day AND operation=:operation ORDER BY id DESC LIMIT 1) "
            "AND status='PENDING'");
        const std::string status=msg.fields[39]=="00"?"APPROVED":"DECLINED";
        update.bind(":status",std::string_view(status));
        update.bind(":code",std::string_view(msg.fields[39]));
        const std::string completed=now_utc();
        update.bind(":completed",std::string_view(completed));
        update.bind(":stan",std::string_view(stan));
        update.bind(":rrn",std::string_view(rrn));
        update.bind(":day",std::string_view(day));
        update.bind(":operation",std::string_view(operation));
        (void)update.step();
    }
    tx.commit();
}
//Function to check if the frame is complete
bool Session::is_frame_complete(const std::string& pending) {
    constexpr std::size_t header_size = 2;

    if (pending.size() < header_size)
        return false;

    const auto b0 = static_cast<unsigned char>(pending[0]);
    const auto b1 = static_cast<unsigned char>(pending[1]);

    const std::size_t length = (static_cast<std::size_t>(b0) << 8U) | b1;

    return length > 0 && pending.size() >= header_size + length;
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
        if(pending.size()-header_size<length)return; //Does not continue if the message is not complete
        const std::string payload=pending.substr(header_size,length); //Extacts the complete message
        try {
            const auto message = parser.parse(payload);
            // Only Authorizer responses are persisted here.
            if (std::string(direction) == "response") {
                try { record_transaction(message, direction);}
                catch (const std::exception& error) {
                    log( std::string("Database persistence failed: ") + error.what() );
                }
            }

            const auto count = std::count(message.present.begin(),message.present.end(),true);

            log(std::string(direction) +" ISO8583 MTI=" + message.mti +" fields=" + std::to_string(count));

        }
        catch (const ParseError& error) {
            log(std::string(direction) +" unparsed ISO8583 frame: " +error.what());
        }
        pending.erase(0,header_size+length);
    }
}
Session::Session(asio::io_context& io,tcp::endpoint destination)
    : client_(io),authorizer_(io),destination_(destination) {
    const char* path=std::getenv("ISO8583_DB_PATH");
    if(path && *path) {
        try {database_=std::make_unique<Database>(path);}
        catch(const std::exception& error){log(std::string("Database unavailable: ")+error.what());}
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
        if(self->stopped_) return;
        if(error==asio::error::eof){self->client_eof_=true;self->half_close(self->authorizer_);self->finish_if_done();}
        else if(error){self->stop();}
        else {
            self->forward_requests_.append(self->to_authorizer_.data(), bytes);// Accumulate bytes for forwarding.
            self->observe_frames(self->pending_requests_,self->to_authorizer_.data(),bytes,"request"); //Reads bits received and appends the information 
            // Process complete frames, validate and decide whether to forward.
            self->write_next_request();
            /*
            asio::async_write(self->authorizer_,asio::buffer(self->to_authorizer_.data(),bytes),[self](const boost::system::error_code& write_error,std::size_t){ //Sends bits read to the authorizer
                if(write_error)self->stop();
                else if(!self->stopped_)self->read_client();
            });
            */
        }
    });
}


void Session::write_next_request() {
    if (stopped_) return;

    constexpr std::size_t header_size = 2;

    // Wait until the complete header is available.
    if (forward_requests_.size() < header_size) {
        read_client();
        return;
    }

    // Extract the payload length from the header.
    const auto b0 = static_cast<unsigned char>(forward_requests_[0]);
    const auto b1 = static_cast<unsigned char>(forward_requests_[1]);

    const std::size_t length =
        (static_cast<std::size_t>(b0) << 8U) | b1;

    // Validate frame length.
    if (length == 0) {
        log("request invalid frame length");
        stop();
        return;
    }

    // Wait until the complete frame is available.
    if (!is_frame_complete(forward_requests_)) {
        read_client();
        return;
    }

    const std::size_t frame_size = header_size + length;

    // Extract one complete frame.
    auto frame = std::make_shared<std::string>(
        forward_requests_.substr(0, frame_size)
    );

    // Remove the extracted frame from the forwarding buffer.
    forward_requests_.erase(0, frame_size);

    static const Iso8583Parser parser{};

    ParsedMessage message{};

    try {
        const std::string payload = frame->substr(header_size, length);
        message = parser.parse(payload);
    }
    catch (const ParseError& error) {
        log(
            std::string("Invalid ISO8583 request: ") +
            error.what()
        );
        stop();
        return;
    }

    // Validate the complete ISO8583 message.
    const ValidationResult result =
        validate_request(message, database_.get());

    // Technical error: do not forward or generate a business decline.
    if (result.technical_error) {
        log("Request validation failed due to a technical error");
        stop();
        return;
    }

    // Local decline.
    if (!result.valid) {
        log(
            "Request locally declined, MTI=" +
            message.mti +
            " DE39=" +
            result.response_code
        );

        // Persist the original request as DECLINED.
        try {
            record_transaction(
                message,
                "request",
                "DECLINED",
                result.response_code.c_str()
            );
        }
        catch (const std::exception& error) {
            log(
                std::string("Local decline persistence failed: ") +
                error.what()
            );
        }

        // Build and queue the local response.
        try {
            auto response = std::make_shared<std::string>(
                build_local_response(message, result.response_code)
            );

            enqueue_client_write(response);
        }
        catch (const std::exception& error) {
            log(
                std::string("Local response construction failed: ") +
                error.what()
            );

            stop();
            return;
        }

        write_next_request();
        return;
    }

    // Valid request: persist as PENDING.
    try {
        record_transaction(message, "request");
    }
    catch (const std::exception& error) {
        // Preserve forwarding behavior if persistence fails.
        log(
            std::string("Database persistence failed: ") +
            error.what()
        );
    }

    // Forward the original, unmodified frame to the Authorizer.
    auto self = shared_from_this();

    asio::async_write(
        authorizer_,
        asio::buffer(*frame),
        [self, frame](
            const boost::system::error_code& error,
            std::size_t
        ) {
            if (self->stopped_)
                return;

            if (error) {
                self->stop();
                return;
            }

            // Process the next complete request.
            self->write_next_request();
        }
    );
}


void Session::read_authorizer() {
    auto self=shared_from_this();
    authorizer_.async_read_some(asio::buffer(to_client_),[self](const boost::system::error_code& error,std::size_t bytes){
        if(self->stopped_)return;
        if(error==asio::error::eof){self->authorizer_eof_=true;self->finish_if_done();}
        else if(error){self->stop();}
        else {
            // Accumulate bytes for forwarding
            self->forward_responses_.append(self->to_client_.data(), bytes);
            // Analyze and persist complete ISO8583 messages
            self->observe_frames(self->pending_responses_,self->to_client_.data(),bytes,"response");
            // Check and forward complete frames
            self->write_next_response();
            /*
            asio::async_write(self->client_,asio::buffer(self->to_client_.data(),bytes),[self](const boost::system::error_code& write_error,std::size_t){
                if(write_error)self->stop();
                else if(!self->stopped_)self->read_authorizer();
            });
            */
        }
    });
}

void Session::write_next_response() {
    if (stopped_) return;
    constexpr std::size_t header_size = 2;

    // Process all complete frames currently available
    while (true) {
        // Wait until the complete header is available
        if (forward_responses_.size() < header_size) {
            read_authorizer();
            return;
        }

        // Extract the payload length from the header.
        const auto b0 = static_cast<unsigned char>(forward_responses_[0]);
        const auto b1 = static_cast<unsigned char>(forward_responses_[1]);
        const std::size_t length = (static_cast<std::size_t>(b0) << 8U) | b1;

        // Validate frame length
        if (length == 0) {
            log("response invalid frame length");
            stop();
            return;
        }

        // Check whether the complete frame is available
        if (!is_frame_complete(forward_responses_)) {
            read_authorizer();
            return;
        }

        const std::size_t frame_size = header_size + length;

        // Extract one complete frame.
        auto frame = std::make_shared<std::string>(forward_responses_.substr(0, frame_size));

        // Remove the extracted frame from the forwarding buffer
        forward_responses_.erase(0, frame_size);

        // Queue the frame for delivery to the client
        enqueue_client_write(frame);

        // Continue processing any additional complete frames
    }
}
void Session::enqueue_client_write(std::shared_ptr<std::string> frame) {
    if (stopped_ || !frame) return;

    client_write_queue_.push_back(std::move(frame));

    // Start writing only if there is no active write.
    if (!client_write_in_progress_) {
        write_next_client();
    }
}
void Session::write_next_client() {
    if (stopped_) return;

    if (client_write_queue_.empty()) {
        client_write_in_progress_ = false;
        finish_if_done();
        return;
    }

    client_write_in_progress_ = true;

    auto frame = client_write_queue_.front();
    auto self = shared_from_this();

    asio::async_write(client_,asio::buffer(*frame),[self, frame](
            const boost::system::error_code& error,
            std::size_t
        ) {
            if (self->stopped_)
                return;

            if (error) {
                self->stop();
                return;
            }

            // Remove the frame that was just written.
            self->client_write_queue_.pop_front();

            // Process the next queued frame.
            self->write_next_client();
        }
    );
}
void Session::half_close(tcp::socket& socket) {
    boost::system::error_code ignored;
    socket.shutdown(tcp::socket::shutdown_send,ignored);
}
void Session::finish_if_done() {
    // The Authorizer has finished sending responses.
    // Wait until all queued responses have reached the client.
    if (authorizer_eof_ &&
        client_write_queue_.empty() &&
        !client_write_in_progress_) {

        half_close(client_);
    }

    // Close the session only after both sides reached EOF
    // and no client writes remain pending.
    if (client_eof_ &&
        authorizer_eof_ &&
        client_write_queue_.empty() &&
        !client_write_in_progress_) {

        stop();
    }
}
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
