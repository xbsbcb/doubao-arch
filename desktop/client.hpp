#pragma once
#include <cstdint>
#include <array>
#include <deque>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include <sys/types.h>
namespace db {
using std::string;
using std::string_view;
int64_t clockMs();
struct Candidate {
    string word;
    size_t consumed;
};
struct Choices {
    string reading;
    std::vector<Candidate> items;
};
struct Paths {
    string root;
    string python,assets;
    string resource(const string &relative)const;
    explicit Paths(string root);
};

class Child {
    int channel_=-1;
    pid_t pid_=-1;
public:
    Child()=default;
    Child(const Child&)=delete;
    Child& operator=(const Child&)=delete;
    ~Child();
    int fd() const {return channel_;}
    bool start(std::vector<string> arguments);
    bool sendPacket(string_view text);
    void closeChannel();
    static void collect();
};

struct Topic {
    string word;
    std::vector<string> codes;
    bool entity=false;
};
class Vocabulary;
enum class Lookup {Waiting,Ready,Failed};
class Converter {
    const Paths &paths_;
    Child child_,analyzer_;
    uint64_t nextAnalysis_=0;
    int64_t analyzerRetry_=0;
    std::unique_ptr<Vocabulary> words_;
    int64_t recheckWords_=0;
    uint64_t wordsInode_=0;
    bool warm_=false;
    std::array<Choices,26> initials_{};
    bool queryEngine(const string &raw, Choices &out);
    bool sendQuery(const string &raw,int64_t budget);
    Lookup readQuery(Choices &out,bool wait);
    void addVocabulary(const string &request,Choices &out);
    string activeQuery_;
    int64_t lookupDeadline_=0;
    int64_t attempted_=0,lastQuery_=0;
public:
    explicit Converter(const Paths &paths);
    ~Converter();
    bool start();
    bool query(const string &raw, Choices &out);
    bool beginLookup(const string &raw);
    Lookup finishLookup(Choices &out);
    bool initialPreview(const string &request,Choices &out) const;
    int lookupFd()const{return activeQuery_.empty()?-1:child_.fd();}
    int64_t lookupExpiry()const{return lookupDeadline_;}
    void maintainAnalyzer();
    void releaseIdle(int64_t now);
    void prepareKeyboard();
    void primeInitials();
    uint64_t analyze(const string &text);
    bool pollTerms(uint64_t request,std::vector<Topic> &out);
    void close(){ child_.closeChannel(); warm_=false;activeQuery_.clear();lookupDeadline_=0; }
};

struct VoiceHints {
    std::vector<string> terms;
    string recent;
};
class Dictation {
    const Paths &paths_;
    Child child_;
public:
    string draft;
    bool preview=false,inlineText=false;
    int seconds=0,level=0;
    bool stopping=false;
    bool hold=false;
    int64_t deadline=0;
    explicit Dictation(const Paths &paths):paths_(paths){}
    bool start(bool held,const VoiceHints &hotwords);
    bool finish();
    void draining();
    void close();
    int fd() const {return child_.fd();}
    bool running() const {return fd()>=0;}
};
}
