#include "iso8583_parser.hpp"

#include <utility>
#include <algorithm>
#include <iostream>
#include <string>
#include <cctype>

namespace payment_gateway {

Iso8583Parser::Iso8583Parser(FieldTable fields)
    : fields_(std::move(fields)) {}

Iso8583Parser::FieldTable Iso8583Parser::nibss_fields() {
    FieldTable table{};
    // TODO 4: Describe the supported NIBSS Data Elements.
    // Example syntax (check the specification before entering a DE):
    // table[3] = {FieldFormat::fixed, 6};
    // For FIXED, 'maximum' is the exact field width.
    // For LLVAR/LLLVAR, 'maximum' is the largest allowed data length.
    table[2] = {FieldFormat::llvar,19};
    table[3] = {FieldFormat::fixed,6};
    table[4] = {FieldFormat::fixed,12};
    table[5] = {FieldFormat::fixed,12};
    table[7] = {FieldFormat::fixed,10};
    table[9] = {FieldFormat::fixed,8};
    table[11] = {FieldFormat::fixed,6};
    table[12] = {FieldFormat::fixed,6};
    table[13] = {FieldFormat::fixed,4};
    table[14] = {FieldFormat::fixed,4};
    table[15] = {FieldFormat::fixed,4};
    table[16] = {FieldFormat::fixed,4};
    table[18] = {FieldFormat::fixed,4};
    table[22] = {FieldFormat::fixed,3};
    table[23] = {FieldFormat::fixed,3};
    table[25] = {FieldFormat::fixed,2};
    table[26] = {FieldFormat::fixed,2};
    table[28] = {FieldFormat::fixed,8}; //To check the x+n8
    table[29] = {FieldFormat::fixed,8}; //To check the x+n8
    table[30] = {FieldFormat::fixed,8};
    table[31] = {FieldFormat::fixed,8};
    table[32] = {FieldFormat::llvar,11};
    table[33] = {FieldFormat::lllvar,11};
    table[35] = {FieldFormat::llvar,37};
    table[37] = {FieldFormat::fixed,12};
    table[38] = {FieldFormat::fixed,6};
    table[39] = {FieldFormat::fixed,2};
    table[40] = {FieldFormat::fixed,3};
    table[41] = {FieldFormat::fixed,8};
    table[42] = {FieldFormat::fixed,15};
    table[43] = {FieldFormat::fixed,40};
    table[44] = {FieldFormat::llvar,25};
    table[45] = {FieldFormat::llvar,76};
    table[48] = {FieldFormat::lllvar,999};
    table[49] = {FieldFormat::fixed,3};
    table[50] = {FieldFormat::fixed,3};
    table[52] = {FieldFormat::fixed,16};
    table[53] = {FieldFormat::fixed,96};
    table[54] = {FieldFormat::lllvar,120};
    table[55] = {FieldFormat::lllvar,510};
    table[56] = {FieldFormat::lllvar,4};
    table[58] = {FieldFormat::lllvar,11};
    table[59] = {FieldFormat::lllvar,256};
    table[60] = {FieldFormat::lllvar,999};
    table[62] = {FieldFormat::lllvar,999};
    table[63] = {FieldFormat::lllvar,999};//Check LLLLVAR
    table[64] = {FieldFormat::fixed,64};
    table[67] = {FieldFormat::fixed,2};
    table[90] = {FieldFormat::fixed,42};
    table[95] = {FieldFormat::fixed,42};
    table[98] = {FieldFormat::fixed,25};
    table[100] = {FieldFormat::llvar,11};
    table[102] = {FieldFormat::llvar,28};
    table[103] = {FieldFormat::llvar,28};
    table[123] = {FieldFormat::lllvar,15};
    table[124] = {FieldFormat::lllvar,999};//Check LLLLVAR
    table[128] = {FieldFormat::fixed,64};

    return table;
}

std::string Iso8583Parser::parse_fixed(const std::string& wire,
                                       std::size_t& offset,
                                       std::size_t length) {
    // TODO 1: Check the remaining bytes, extract and advance the offset.
    // Secure coding hint: check 'offset > wire.size()' FIRST. Then compare
    // 'length > wire.size() - offset' to avoid addition overflow.
    if(offset > wire.size() || length > wire.size() - offset) throw ParseError("Truncated field"); //Not enogh character to read
    auto value = wire.substr(offset,length);
    offset+=length;
    return value;
}

std::string Iso8583Parser::parse_llvar(const std::string& wire,
                                       std::size_t& offset,
                                       std::size_t maximum) {
    // TODO 2: Read and validate a TWO-digit decimal length prefix.
    // Reject non-digits, oversized lengths and truncated values.
    if (offset > wire.size() || 2 > wire.size() - offset) throw ParseError("Truncated field"); //Not enogh character to read the prefix
    auto prefix = wire.substr(offset,2);
    bool isNumber = std::all_of(
        prefix.begin(),
        prefix.end(),
        [](unsigned char c) {
            return std::isdigit(c);
        }
    );
    if(!isNumber) throw ParseError("Invalid digits for length");//Prefix is not a number
    std::size_t length  = std::stoul(prefix);
    if(length > maximum) throw ParseError("Invalid prefix length"); //Bigger than maximun length allowed
    offset+=2;
    if(offset > wire.size() || length > wire.size() - offset) throw ParseError("Truncated field");//Not enogh character to read
    auto value = wire.substr(offset,length);
    offset+=length;
    return value;
}

std::string Iso8583Parser::parse_lllvar(const std::string& wire,
                                        std::size_t& offset,
                                        std::size_t maximum) {
    // TODO 2: Same operation, with a THREE-digit decimal length prefix.
    // Consider sharing a private helper with parse_llvar.
    if (offset > wire.size() || 3 > wire.size() - offset) throw ParseError("Truncated field"); //Not enogh character to read the prefix
    auto prefix = wire.substr(offset,3);
    bool isNumber = std::all_of(
        prefix.begin(),
        prefix.end(),
        [](unsigned char c) {
            return std::isdigit(c);
        }
    );
    if(!isNumber) throw ParseError("Invalid digits for length");//Prefix is not a number
    std::size_t length  = std::stoul(prefix);
    if(length > maximum) throw ParseError("Invalid prefix length"); //Bigger than maximun length allowed
    offset+=3;
    if(offset > wire.size() || length > wire.size() - offset) throw ParseError("Truncated field"); //Not enogh character to read
    auto value = wire.substr(offset,length);
    offset+=length;
    return value;
}

Iso8583Parser::PresenceMap Iso8583Parser::parse_bitmaps(
    const std::string& wire, std::size_t& offset) {
    PresenceMap presence{};
    // TODO 3: Decode primary and optional secondary ASCII-hex bitmaps.
    // Validate hex characters and guard every read against truncation.
    if(wire.empty()) throw ParseError("Wire is empty"); //Wire is not empty
    if(offset >= wire.size()) throw ParseError("Invalid position");
    if(!isxdigit(wire[offset])) throw ParseError("Invalid character in Bitmap");//Invalid character in the primary bitmap
    int first_digit = std::stoi(std::string(1, wire[offset]), nullptr, 16);
    size_t length = (first_digit > 7) ? 32 : 16;
    
    if(wire.size() - offset < length) throw ParseError("Truncated field"); //Wire has at least 16 digits

    std::string bitmap = wire.substr(offset,length); //Extract the primary bitmap
    
    if(!all_of(
        bitmap.begin(),
        bitmap.end(),
        [](unsigned char c) {
            return std::isxdigit(c);
        })
    ) throw ParseError("Invalid character in Bitmap");//Invalid character in the primary bitmap

    // Decode bitmap
    for (size_t i = 0; i < bitmap.size() / 2; i++) {
        int byte = std::stoi(bitmap.substr(i * 2, 2), nullptr, 16);
        for (size_t j = 0; j < 8; j++) {
            if (byte & (1 << (7 - j))) {
                size_t de = (i * 8) + j + 1;

                if (de != 1) presence[de] = true;
            }
        }
    }
    // Advance offset
    offset += length;

    return presence;
}

ParsedMessage Iso8583Parser::parse(const std::string& payload) const {
    ParsedMessage message{};
    // TODO 5:
    // 1. Extract exactly four bytes of MTI.
    if(payload.empty()) throw ParseError("Payload is empty");
    size_t cursor = 0;
    if (payload.size() - cursor < 4) throw ParseError("Truncated MTI field");
    message.mti = payload.substr(cursor,4);
    cursor+=4;
    // 2. Decode bitmap(s).
    message.present = parse_bitmaps(payload,cursor); //Give us the list of DE that are set 1
    // 3. For each present DE, look up fields_[de].
    // 4. Dispatch to FIXED, LLVAR or LLLVAR.
    // 5. Reject unsupported DEs and extra bytes after the last field. 
    for (std::size_t de = 2; de <= 128; ++de) {
        if (!message.present[de]) continue;

        const FieldSpec& spec = fields_[de]; //Access to fields spec

        switch (spec.format) {
            case FieldFormat::fixed:
                message.fields[de] = parse_fixed(payload,cursor,spec.maximum);
                break;

            case FieldFormat::llvar:
                message.fields[de] = parse_llvar(payload,cursor,spec.maximum);
                break;

            case FieldFormat::lllvar:
                message.fields[de] = parse_lllvar(payload,cursor,spec.maximum);
                break;
            case FieldFormat::unused:
                throw ParseError("Unsupported Data Element");
                break;
        }
    }

    // 6. Return only a complete ParsedMessage.
    if (cursor != payload.size()) throw ParseError("Unexpected trailing data");

    return message;
}

} // namespace payment_gateway
