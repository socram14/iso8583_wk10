#pragma once


#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <poll.h>
#include <cerrno>
#include <string>
#include <cstring>

#include "endpoint.hpp"
#include "logger.hpp"


bool send_all(int fd, const char* data, size_t len) {
    while (len > 0) {
        ssize_t n = send(fd, data, len, MSG_NOSIGNAL);
        if (n == -1) {
            if (errno == EINTR) {
                continue;
            }
            int error = errno;
            Logger::log("ERROR", std::string("send() failed: ") + strerror(error));
            return false;
        }
        if (n == 0) {
            Logger::log("ERROR", "send() returned 0");
            return false;
        }
        data += n;
        len -= static_cast<size_t>(n);
    }

    return true;
}

void handle_session(int clientSocket, EndPoint destination) {
    //clientSocket: conexión que recibiste mediante accept().
    //authorizerSocket: conexión que creaste mediante socket() 
    // y conectaste al authorizer usando connect().

    int authSocket = socket(AF_INET, SOCK_STREAM, 0);
    if (authSocket == -1) { //If connection fails
        Logger::log("ERROR", "Failed to create authorizer socket");
        close(clientSocket);
        return;
    }
    //Socket for the authorizer
    sockaddr_in auth_addr{};
    auth_addr.sin_family = AF_INET;
    auth_addr.sin_port = htons(destination.port);
    if(inet_pton(AF_INET, destination.ip.c_str(), &auth_addr.sin_addr) != 1) {
       Logger::log("ERROR", "Invalid authorizer IP address");
        close(authSocket);
        close(clientSocket);
        return;
    }
    if (connect(authSocket, reinterpret_cast<sockaddr*>(&auth_addr), sizeof auth_addr) == -1) {
        // the authorizer is unreachable: close both sockets and end this session only
        Logger::log("ERROR", "Failed to connect to authorizer");
        close(authSocket);
        close(clientSocket);
        return;
    }
    Logger::log("INFO", "Authorizer connection established");
    pollfd fds[2] = {
        { clientSocket, POLLIN, 0 }, //Supervises if the client has sent information
        { authSocket, POLLIN, 0 }, //Suvervises if the authorizer has sent information
    };
    //int ready = poll(fds, 2, -1);   // -1 means wait with no timeout
    // then check fds[0].revents and fds[1].revents for POLLIN, POLLHUP or POLLERR

    while (true) {
        int ready = poll(fds, 2, -1);
        // Error en poll()
        if (ready == -1) {
            if (errno == EINTR) {
                continue;
            }
            Logger::log("ERROR","poll() failed");
            break;
        }

        // Check socket errors
        if (fds[0].revents & (POLLERR | POLLNVAL)) {
            Logger::log("ERROR", "Client socket reported POLLERR or POLLNVAL");
            break;
        }

        if (fds[1].revents & (POLLERR | POLLNVAL)) {
            Logger::log("ERROR", "Authorizer socket reported POLLERR or POLLNVAL");
            break;
        }

        // Check hangup without pending readable data
        if ((fds[0].revents & POLLHUP) && !(fds[0].revents & POLLIN)) {
            Logger::log("INFO", "Client disconnected (POLLHUP)");
            break;
        }

        if ((fds[1].revents & POLLHUP) && !(fds[1].revents & POLLIN)) {
            Logger::log("INFO", "Authorizer disconnected (POLLHUP)");
            break;
        }

        // Client
        if (fds[0].revents & POLLIN) {
            char buf[4096];
            ssize_t n = recv(clientSocket, buf, sizeof buf, 0);
            if (n == 0) {
                Logger::log("INFO", "Client disconnected");
                break; // Client closed connection
            }
            if (n == -1) {
                if (errno == EINTR) {
                    continue;
                }
                Logger::log("ERROR","recv() from client failed: ");
                break; // Receiving error
            }
            if (!send_all(authSocket, buf, static_cast<size_t>(n))) {
                Logger::log("ERROR","Failed to forward data to authorizer");
                break; // Sending error
            }
        }

        // Authorizer
        if (fds[1].revents & POLLIN) {
            char buf[4096];
            ssize_t n = recv(authSocket, buf, sizeof buf, 0);
            if (n == 0) {
                Logger::log("INFO", "Authorizer disconnected");
                break; // Authorizer closed connection
            }
            if (n == -1) {
                if (errno == EINTR) {
                    continue;
                }
                Logger::log("ERROR","recv() from authorizer failed: ");
                break; // Receiving error
            }
            if (!send_all(clientSocket, buf, static_cast<size_t>(n))) {
                Logger::log("ERROR", "Failed to forward data to client");
                break; // Sending error
            }
        }
    }
    close(clientSocket);
    close(authSocket);
}