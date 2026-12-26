#pragma once
#include <cstdint>
#include <string>

namespace db {
// One asynchronous focus-in request for the application and its logical output.
// Keep only the input policy and geometry after parsing the responses.
class FocusedApp {
    int fd_=-1;
    int64_t due_=0;
    std::string reply_;
    bool chat_=false;
    bool gotWindow_=false;
    int outputHeight_=0;
    void parse(const char *line);
    void finish();
public:
    ~FocusedApp(){finish();}
    void begin(bool enabled);
    void pump();
    int fd()const{return fd_;}
    int64_t expiry()const{return due_;}
    bool chat()const{return chat_;}
    int outputHeight()const{return outputHeight_;}
};
}
