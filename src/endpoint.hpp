#pragma once

#include <string>
#include <cstdint>
//Regular expressions
#include <regex>
#include <iostream>

struct EndPoint {
    std::string ip;
    uint16_t port;
};

bool validateIP(std::string address, EndPoint& endpoint) {
    std::regex pattern(R"(^((25[0-5]|2[0-4][0-9]|1[0-9]{2}|[1-9]?[0-9])\.){3}(25[0-5]|2[0-4][0-9]|1[0-9]{2}|[1-9]?[0-9]):([0-9]{1,5})$)");
    std::smatch matches;

    if (std::regex_match(address, matches, pattern)) {
        // Separar IP y puerto
        std::string ip = address.substr(0, address.find(':'));
        std::string string_port = matches[4];

        int portNumber = std::stoi(string_port);

        if (portNumber >= 1 && portNumber <= 65535) {
            unsigned long port = std::stoul(string_port);
            std::cout <<"IP: "<< ip << " PORT: "<< port << std::endl; 
            endpoint.ip = ip;
            endpoint.port = static_cast<uint16_t>(port);
            return true;
        } else {
            std::cout << "Port " <<portNumber << " out of range" << std::endl;
            return false;
        }

    } else {
        std::cout << "Invalida IP address" << std::endl;
        return false;
    }
}