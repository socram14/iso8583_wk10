#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <poll.h>
#include <cerrno>
#include <thread>

//Strings
#include <string>
//Standard library
#include <iostream>
//Logger given by Luiz
#include "logger.hpp"
#include "endpoint.hpp"

bool send_all(int fd, const char* data, size_t len) {
    while (len > 0) {
        ssize_t n = send(fd, data, len, MSG_NOSIGNAL);
        if (n == -1) {
            if (errno == EINTR) continue;  // interrupted: try again
            return false;                  // broken connection
        }
        data += n;
        len  -= static_cast<size_t>(n);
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
            break;
        }

        // Check socket errors
        if (fds[0].revents & (POLLERR | POLLNVAL)) {
            break;
        }

        if (fds[1].revents & (POLLERR | POLLNVAL)) {
            break;
        }

        // Check hangup without pending readable data
        if ((fds[0].revents & POLLHUP) && !(fds[0].revents & POLLIN)) {
            break;
        }

        if ((fds[1].revents & POLLHUP) && !(fds[1].revents & POLLIN)) {
            break;
        }

        // Cliente
        if (fds[0].revents & POLLIN) {
            char buf[4096];
            ssize_t n = recv(clientSocket, buf, sizeof buf, 0);
            if (n == 0) {
                break; // Client closed connection
            }
            if (n == -1) {
                if (errno == EINTR) {
                    continue;
                }
                break; // Receiving error
            }
            if (!send_all(authSocket, buf, static_cast<size_t>(n))) {
                break; // Sending error
            }
        }

        // Authorizer
        if (fds[1].revents & POLLIN) {
            char buf[4096];
            ssize_t n = recv(authSocket, buf, sizeof buf, 0);
            if (n == 0) {
                break; // Authorizer closed connection
            }
            if (n == -1) {
                if (errno == EINTR) {
                    continue;
                }
                break; // Receiving error
            }
            if (!send_all(clientSocket, buf, static_cast<size_t>(n))) {
                break; // Sending error
            }
        }
    }
    close(clientSocket);
    close(authSocket);
}

int main(int argc, char* argv[]) {
    //Validate the the number of arguments is 3
    if(argc != 3) {
        std::cout << "Invalid number of arguments"<<std::endl;
        return 1;
    }

    EndPoint listenAddress, destinationAddress;
    if(!validateIP(argv[1],listenAddress) || !validateIP(argv[2],destinationAddress)) return 0;

    
    
    int lisentenSocket = socket(AF_INET, SOCK_STREAM, 0); //fd = file description, reference to the source managed by the OS
    if(lisentenSocket == -1) {//Fail during creation and returned -1
        std::cout<<"An error happend while defining the socket"; 
        return 1;
    }

    sockaddr_in addr{}; //Creation of the structure that contains the IPv4 address information.
    addr.sin_family = AF_INET; //Says that uses IPV4 address
    addr.sin_port = htons(listenAddress.port); // Host TO Network Short, establishes which port it is going to use
    //It converts a 16-bit integer into network byte order (big-endian).
    //This converts the textual IP address into its binary representation.
    if(inet_pton(AF_INET, listenAddress.ip.c_str(), &addr.sin_addr) != 1) {
        std::cout<<"An error happend while converting IP address to binary representation"<<std::endl; 
        perror("Binary convertion failed");
        return 1;
    }
    // returns 1 if the address is valid
    int yes = 1;
    //Sets socket configuration to know how it would work
    if(setsockopt(lisentenSocket, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes) == -1) {
        std::cout<<"An error happend while defining the socket options"<<std::endl; 
        perror("setsockopt failed");
        close(lisentenSocket);
        return 1;
    }
    // Stablishes an address to work
    if(bind(lisentenSocket, reinterpret_cast<sockaddr*>(&addr), sizeof addr) == -1 ) {
        std::cout<<"An error happend while defining the socket address"<<std::endl; 
        perror("Bind failed");
        close(lisentenSocket);
        return 1;
    }
    //Starts to heard requests
    if(listen(lisentenSocket, 64) == -1){
        std::cout<<"An error happend while starting the socket liseting"<<std::endl; 
        perror("Socket liseting failed");
        close(lisentenSocket);
        return 1;
    }
    
    std::cout << "Everythong right :)"<<std::endl;
    while (true) {
        //First argument: The socket that is liseting to messages
        //Second argument: Client's address which is optional if we do not have it
        //Third argument: Size of (sizeof() function) client's address
        int client = accept(lisentenSocket, nullptr, nullptr);

        //Catch if something goes wrong
        if (client == -1) {
            if (errno == EINTR) continue;
            // log the error and keep accepting
            Logger::log("ERROR","Fail to accept the connection");
            continue;
        }
        Logger::log("INFO","Successful connection for client " + std::to_string(client));
        std::thread(handle_session, client,destinationAddress).detach();
    }

    return 0;
}