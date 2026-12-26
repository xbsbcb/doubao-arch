// Diagnostic query uses the same local vocabulary, pins and permissions as the desktop.
#include "client.hpp"
#include "settings.hpp"
#include <algorithm>
#include <cstdio>
#include <json-c/json.h>
int main(int argc,char **argv) {
    if(argc!=3)return 64;
    db::Paths paths(argv[1]);
    db::Converter engine(paths);
    std::string code=argv[2];
    if(code.size()>64||code.empty()||code.find_first_not_of("abcdefghijklmnopqrstuvwxyz'")!=std::string::npos)return 64;
    db::Choices choices;
    if(!engine.query(code,choices))return 1;
    const auto &config=db::settings();
    if(auto it=config.dictionary.find(code);it!=config.dictionary.end()){
        for(auto w=it->second.rbegin();w!=it->second.rend();++w){
            std::erase_if(choices.items,[&](const db::Candidate &c){return c.word==*w;});
            choices.items.insert(choices.items.begin(),{*w,code.size()});
        }
    }
    auto *result=json_object_new_array();
    for(const auto &c:choices.items) {
        auto *row=json_object_new_array();
        json_object_array_add(row,json_object_new_string(c.word.c_str()));
        json_object_array_add(row,json_object_new_int(c.consumed));
        if(!json_object_array_length(result))
            json_object_array_add(row,json_object_new_string(choices.reading.c_str()));
        json_object_array_add(result,row);
    }
    puts(json_object_to_json_string_ext(result,JSON_C_TO_STRING_PLAIN));
    json_object_put(result);
}
