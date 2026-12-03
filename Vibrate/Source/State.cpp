#include "Vibrate.h"
#include <optional>
#include <sstream>

using namespace juce;

namespace
{
// The family's flat state grammar from Crumb. Validate the entire document before invoking JUCE's XML reader.
bool isFlatVibrateXml(std::string_view xml)
{
    if (xml.size() > 1 << 20 || !CharPointer_UTF8::isValidString(xml.data(), (int) xml.size()))
        return false;
    size_t pos = 0;
    auto skip = [&] { while (pos < xml.size() && std::string_view(" \t\r\n").find(xml[pos]) != std::string_view::npos) ++pos; };
    auto name = [&] {
        const size_t start = pos;
        auto first = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == ':'; };
        if (pos < xml.size() && first(xml[pos]))
            while (++pos < xml.size() && (first(xml[pos]) || (xml[pos] >= '0' && xml[pos] <= '9') || xml[pos] == '-' || xml[pos] == '.')) {}
        return xml.substr(start, pos - start);
    };
    std::string_view stack[2];
    int depth = 0;
    bool complete = false, declaration = false;
    skip();
    while (pos < xml.size() && !complete)
    {
        if (xml[pos++] != '<' || pos == xml.size()) return false;
        const bool decl = xml[pos] == '?', closing = xml[pos] == '/';
        pos += decl || closing ? 1 : 0;
        const auto tag = name();
        if (tag.empty() || (decl && (declaration || depth != 0 || tag != "xml"))) return false;
        if (closing)
        {
            skip();
            if (depth == 0 || stack[depth - 1] != tag || pos == xml.size() || xml[pos++] != '>') return false;
            complete = --depth == 0;
        }
        else
        {
            std::vector<std::string_view> keys;
            for (;;)
            {
                const auto before = pos;
                skip();
                if (pos == xml.size()) return false;
                if (xml[pos] == '/' || xml[pos] == '>' || (decl && xml[pos] == '?')) break;
                if (pos == before) return false; // attributes require separating whitespace
                const auto key = name();
                if (key.empty() || std::find(keys.begin(), keys.end(), key) != keys.end()) return false;
                keys.push_back(key);
                skip();
                if (pos == xml.size() || xml[pos++] != '=') return false;
                skip();
                if (pos == xml.size() || (xml[pos] != '\'' && xml[pos] != '"')) return false;
                const char quote = xml[pos++];
                while (pos < xml.size() && xml[pos] != quote)
                {
                    const auto c = (unsigned char) xml[pos++];
                    if (c == '<' || (c < 32 && c != 9 && c != 10 && c != 13)) return false;
                    if (c != '&') continue;
                    const auto end = xml.find(';', pos);
                    if (end == std::string_view::npos) return false;
                    const auto ref = xml.substr(pos, end - pos);
                    if (ref != "amp" && ref != "lt" && ref != "gt" && ref != "quot" && ref != "apos")
                    {
                        if (ref.empty() || ref[0] != '#') return false; // before substr: "&;" has nothing to skip
                        const bool hex = ref.size() > 1 && ref[1] == 'x';
                        const auto digits = ref.substr(hex ? 2 : 1);
                        if (digits.empty() || digits.size() > 7
                            || digits.find_first_not_of(hex ? "0123456789abcdefABCDEF" : "0123456789") != std::string_view::npos)
                            return false;
                        const auto code = std::stoul(std::string(digits), nullptr, hex ? 16 : 10);
                        if (!(code == 9 || code == 10 || code == 13 || (code >= 32 && code <= 0xd7ff) || (code >= 0xe000 && code <= 0xfffd) || (code >= 0x10000 && code <= 0x10ffff))) return false;
                    }
                    pos = end + 1;
                }
                if (pos++ == xml.size()) return false;
            }
            const bool empty = xml[pos] == '/';
            if ((decl || empty) && xml[pos++] != (decl ? '?' : '/')) return false;
            if (pos == xml.size() || xml[pos++] != '>') return false;
            if (decl) declaration = true;
            else
            {
                if (depth == 2 || (depth == 0 && tag != "VIBRATE")) return false;
                stack[depth] = tag;
                depth += empty ? 0 : 1;
                complete = depth == 0;
            }
        }
        skip();
    }
    return complete && pos == xml.size();
}

std::unique_ptr<XmlElement> decode(std::string_view x) { return isFlatVibrateXml(x) ? XmlDocument::parse(String::fromUTF8(x.data(), (int) x.size())) : nullptr; }
std::optional<double> number(const String& t) // the whole text is one finite number (C locale); else nothing
{
    std::istringstream in(t.toStdString());
    in.imbue(std::locale::classic());
    double v = 0;
    return in >> v && std::isfinite(v) && (in >> std::ws).eof() ? std::optional(jlimit(-1.0e6, 1.0e6, v)) : std::nullopt;
}
} // namespace

struct VibrateProcessor::Transaction
{
    VibrateProcessor& p;
    const ScopedLock writer;
    const bool outer;
    explicit Transaction(VibrateProcessor& processor) : p(processor), writer(p.txLock), outer(!p.busy)
    {
        const ScopedLock lock(p.stateLock);
        if (outer)
        {
            p.serialize(p.committed);
            p.busy = true;
        }
    }

    ~Transaction()
    {
        const ScopedLock lock(p.stateLock);
        if (outer) p.busy = false;
    }
};

void VibrateProcessor::getStateInformation(MemoryBlock& dest)
{
    const ScopedLock lock(stateLock);
    if (busy)
        dest = committed;
    else
        serialize(dest);
}

void VibrateProcessor::serialize(MemoryBlock& dest)
{
    auto state = apvts.copyState();
    state.setProperty("stateVersion", stateVersion, nullptr);
    state.setProperty("editorWidth", editorWidth.load(), nullptr);
    if (const auto xml = state.createXml())
        copyXmlToBinary(*xml, dest);
}

void VibrateProcessor::applyParams(const XmlElement& state)
{
    for (std::size_t i = 0; i < vibrate::ids.size(); ++i)
    {
        auto* parameter = apvts.getParameter(vibrate::ids[i]);
        std::optional<double> value;
        for (const auto* entry : state.getChildWithTagNameIterator("PARAM"))
            if (entry->getStringAttribute("id") == vibrate::ids[i])
            {
                value = number(entry->getStringAttribute("value"));
                break;
            }
        const auto& range = parameter->getNormalisableRange();
        parameter->setValueNotifyingHost(value ? parameter->convertTo0to1(range.snapToLegalValue(static_cast<float>(*value)))
                                               : parameter->getDefaultValue());
    }
}

void VibrateProcessor::setStateInformation(const void* data, int size)
{
    const auto* bytes = static_cast<const char*>(data);
    if (bytes == nullptr || size < 8 || ByteOrder::littleEndianInt(bytes) != 0x21324356
        || ByteOrder::littleEndianInt(bytes + 4) > static_cast<uint32>(size - 8))
        return;
    const auto tree = decode({ bytes + 8, ByteOrder::littleEndianInt(bytes + 4) });
    if (tree == nullptr)
        return;

    const Transaction transaction(*this);
    applyParams(*tree);
    editorWidth = static_cast<int>(jlimit(0.0, 4096.0, number(tree->getStringAttribute("editorWidth")).value_or(0)));
}
