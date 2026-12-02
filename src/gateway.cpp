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
#include "session.hpp"
#include <cstring>



int main(int argc, char* argv[]) {
    //Validate the the number of arguments is 3
    if(argc != 3) {
        std::cout << "Invalid number of arguments, just 2 are allowed"<<std::endl;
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