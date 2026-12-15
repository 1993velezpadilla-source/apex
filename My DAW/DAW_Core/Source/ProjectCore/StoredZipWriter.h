#pragma once
#include <JuceHeader.h>
#include <array>
#include <vector>

namespace DAW
{
// ZIP STORE + data descriptors: fixed 64 KiB working buffer, no whole-WAV
// allocation. JUCE's general ZIP Builder buffers each complete input in RAM.
// ZIP64 is intentionally excluded; callers enforce a 2 GiB package limit.
class StoredZipWriter final
{
public:
    explicit StoredZipWriter(juce::FileOutputStream& output) : out_(output) {}
    bool addFile(const juce::File& file,const juce::String& name)
    {
        auto in=file.createInputStream();
        return in && add(*in,name);
    }
    bool addText(const juce::String& text,const juce::String& name)
    {
        juce::MemoryInputStream in(text.toRawUTF8(),text.getNumBytesAsUTF8(),false);
        return add(in,name);
    }
    bool finish()
    {
        const auto start=out_.getPosition();
        for (const auto& e:entries_)
        {
            out_.writeInt(0x02014b50);out_.writeShort(20);header(e);
            out_.writeShort(0);out_.writeShort(0);out_.writeShort(0);
            out_.writeInt(0);out_.writeInt((int)e.offset);name(e.name);
        }
        const auto end=out_.getPosition();
        out_.writeInt(0x06054b50);out_.writeShort(0);out_.writeShort(0);
        out_.writeShort((short)entries_.size());out_.writeShort((short)entries_.size());
        out_.writeInt((int)(end-start));out_.writeInt((int)start);out_.writeShort(0);
        out_.flush();
        return out_.getStatus().wasOk() && out_.getPosition()<2ll*1024*1024*1024;
    }
private:
    struct Entry {juce::String name;juce::uint32 crc=0,size=0,offset=0;};
    juce::FileOutputStream& out_;
    std::vector<Entry> entries_;
    static const std::array<juce::uint32,256>& table()
    {
        static const auto t=[]
        {
            std::array<juce::uint32,256> values{};
            for (juce::uint32 n=0;n<256;++n)
            {
                auto c=n;
                for (int k=0;k<8;++k)c=(c&1)?0xedb88320u^(c>>1):(c>>1);
                values[n]=c;
            }
            return values;
        }();
        return t;
    }
    void name(const juce::String& text) {out_.write(text.toRawUTF8(),text.getNumBytesAsUTF8());}
    void header(const Entry& e)
    {
        out_.writeShort(20);out_.writeShort(0x0808);out_.writeShort(0);
        out_.writeShort(0);out_.writeShort(33); // 1980-01-01
        out_.writeInt((int)e.crc);out_.writeInt((int)e.size);out_.writeInt((int)e.size);
        out_.writeShort((short)e.name.getNumBytesAsUTF8());out_.writeShort(0);
    }
    bool add(juce::InputStream& in,const juce::String& path)
    {
        if (entries_.size()>=20000 || path.getNumBytesAsUTF8()>65535) return false;
        Entry e;e.name=path;e.offset=(juce::uint32)out_.getPosition();
        out_.writeInt(0x04034b50);header(e);name(path);
        juce::uint32 crc=0xffffffffu;
        juce::int64 size=0;
        std::array<unsigned char,65536> bytes;
        for (;;)
        {
            const int n=in.read(bytes.data(),(int)bytes.size());
            if (n<0) return false;
            if (n==0) break;
            size+=n;
            if (out_.getPosition()+n>=2ll*1024*1024*1024 || !out_.write(bytes.data(),(size_t)n)) return false;
            for (int i=0;i<n;++i)crc=table()[(crc^bytes[(size_t)i])&255]^(crc>>8);
        }
        if (in.getTotalLength()>=0 && in.getTotalLength()!=size) return false;
        e.crc=crc^0xffffffffu;e.size=(juce::uint32)size;
        out_.writeInt(0x08074b50);out_.writeInt((int)e.crc);out_.writeInt((int)e.size);out_.writeInt((int)e.size);
        entries_.push_back(e);
        return out_.getStatus().wasOk();
    }
};
}
