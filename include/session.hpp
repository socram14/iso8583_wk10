#pragma once
#include <boost/asio.hpp>
#include <array>
#include <chrono>
#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include "database.hpp"

namespace payment_gateway {
namespace asio = boost::asio;
using tcp = asio::ip::tcp;
struct ParsedMessage;
class Session : public std::enable_shared_from_this<Session> {
public:
    Session(asio::io_context& io, tcp::endpoint destination);
    tcp::socket& client();
    void start();
private:
    // A forwarded request waiting for its reply
    struct InFlight {
        std::chrono::steady_clock::time_point start;
        asio::steady_timer timer;
    };
    // A frame queued for the client, with an optional action once it is sent
    struct ClientWrite {
        std::shared_ptr<std::string> frame;
        std::function<void()> on_sent;
    };
    void record_transaction(const ParsedMessage& msg,const char* direction,const char* status = nullptr,const char* outcome_code = nullptr);
    void read_client();
    void write_next_request();//Write the next request
    void read_authorizer();
    void write_next_response();//Write next response
    static void half_close(tcp::socket& socket);
    void finish_if_done();
    void stop();
    bool is_frame_complete(const std::string& pending); //Check if the frame is complete
    void observe_frames(std::string& pending, const char* data, std::size_t size, const char* direction);
    void enqueue_client_write(std::shared_ptr<std::string> frame, std::function<void()> on_sent = {});
    void write_next_client();
    void track_request(const std::string& key, std::chrono::steady_clock::time_point start);
    std::function<void()> match_response(const std::string& payload);
    void abandon_in_flight(const char* outcome);
    std::unique_ptr<Database> database_;
    tcp::socket client_;
    tcp::socket authorizer_;
    tcp::endpoint destination_;
    std::array<char,16384> to_authorizer_{};
    std::array<char,16384> to_client_{};
    // Buffers for ISO8583 message processing
    std::string pending_requests_;
    std::string pending_responses_;
    // Buffers for forwarding complete frames
    std::string forward_requests_;
    std::string forward_responses_;
    //For responses
    std::deque<ClientWrite> client_write_queue_;
    std::unordered_map<std::string, std::shared_ptr<InFlight>> in_flight_;
    bool client_write_in_progress_ = false;
    bool client_eof_ = false;
    bool authorizer_eof_ = false;
    bool stopped_ = false;
};
void serve_client(tcp::socket::native_handle_type fd, tcp::endpoint destination);
}
