#pragma once
namespace db {
struct Palette {
    unsigned background=0x181c25, foreground=0xf4f6fd, primary=0x91c3ff,
        selected=0x4166d8, onSelected=0xffffff, muted=0xa1aabd, outline=0x454c5c,
        separator=0x303745, voice=0x86e5dd, error=0xff827f, bar=0x4d576b;
    bool dynamic=false;
};
const Palette &palette();
}
