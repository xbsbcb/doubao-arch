#pragma once
#include "client.hpp"
#include <cstddef>
#include <cstdint>
#include <string_view>
namespace db {
class Vocabulary {
    const unsigned char *bytes_=nullptr;
    size_t length_=0;
    uint32_t entries_=0;
    const uint32_t *table_=nullptr;
    const unsigned char *pool_=nullptr;
    size_t poolSize_=0;
    std::string_view codeAt(uint32_t index)const;
public:
    explicit Vocabulary(const std::string &path);
    ~Vocabulary();
    Vocabulary(const Vocabulary&)=delete;
    Vocabulary& operator=(const Vocabulary&)=delete;
    void merge(std::string_view code,Choices &choices,int mask)const;
    bool available()const{return bytes_!=nullptr;}
};
}
