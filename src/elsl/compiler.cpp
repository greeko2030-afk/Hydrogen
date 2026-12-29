#include "hydrogen/elsl.hpp"

#include <cctype>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <locale>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

namespace hg::elsl {
namespace {

using Words = std::vector<std::uint32_t>;

void emit(Words& out, std::uint16_t op, const Words& args) {
    out.push_back((static_cast<std::uint32_t>(args.size() + 1) << 16) | op);
    out.insert(out.end(), args.begin(), args.end());
}

Words literalString(const std::string& s) {
    Words w(s.size() / 4 + 1, 0);
    for (std::size_t i = 0; i < s.size(); ++i)
        w[i / 4] |= static_cast<std::uint32_t>(static_cast<unsigned char>(s[i])) << (8 * (i % 4));
    return w;
}

struct Value { std::uint32_t id; int width; };
struct Global { std::uint32_t id; int width; bool input; };

class Compiler {
public:
    Compiler(std::string_view src, Stage stage) : src_(src), stage_(stage) { next(); }

    Words run() {
        const std::uint32_t voidType = newId();
        const std::uint32_t fnType = newId();
        const std::uint32_t mainId = newId();
        emit(types_, 19, {voidType});
        emit(types_, 33, {fnType, voidType});

        if (stage_ == Stage::Vertex) {
            const std::uint32_t id = declareVariable(4, false);
            globals_["Position"] = {id, 4, false};
            emit(decorations_, 71, {id, 11, 0});
        }
        while (token_ == "in" || token_ == "out") declaration();

        expect("void");
        expect("main");
        expect("(");
        expect(")");
        expect("{");
        while (token_ != "}") statement();
        expect("}");
        if (!token_.empty()) fail("unexpected text after main");

        Words out{0x07230203u, 0x00010000u, 0u, nextId_, 0u};
        emit(out, 17, {1});
        emit(out, 14, {0, 1});
        Words entry{stage_ == Stage::Vertex ? 0u : 4u, mainId};
        const Words name = literalString("main");
        entry.insert(entry.end(), name.begin(), name.end());
        entry.insert(entry.end(), interface_.begin(), interface_.end());
        emit(out, 15, entry);
        if (stage_ == Stage::Fragment) emit(out, 16, {mainId, 7});
        out.insert(out.end(), decorations_.begin(), decorations_.end());
        out.insert(out.end(), types_.begin(), types_.end());
        emit(out, 54, {voidType, mainId, 0, fnType});
        emit(out, 248, {newId()});
        out.insert(out.end(), body_.begin(), body_.end());
        emit(out, 253, {});
        emit(out, 56, {});
        out[3] = nextId_;
        return out;
    }

private:
    std::string_view src_;
    Stage stage_;
    std::size_t pos_ = 0;
    int line_ = 1;
    int depth_ = 0;
    std::string token_;
    std::uint32_t nextId_ = 1;
    Words decorations_, types_, body_, interface_;
    std::map<int, std::uint32_t> valueTypes_;
    std::map<std::pair<int, int>, std::uint32_t> pointerTypes_;
    std::map<std::uint32_t, std::uint32_t> constants_;
    std::map<std::string, Global> globals_;
    std::map<std::string, Value> locals_;
    std::set<std::pair<bool, std::uint32_t>> locations_;

    [[noreturn]] void fail(const std::string& message) const {
        throw std::runtime_error("line " + std::to_string(line_) + ": " + message);
    }

    static bool isDigit(char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; }
    static bool isWord(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; }

    void next() {
        while (pos_ < src_.size()) {
            const char c = src_[pos_];
            if (c == '\n') { ++line_; ++pos_; }
            else if (std::isspace(static_cast<unsigned char>(c))) ++pos_;
            else if (c == '/' && pos_ + 1 < src_.size() && src_[pos_ + 1] == '/')
                while (pos_ < src_.size() && src_[pos_] != '\n') ++pos_;
            else break;
        }
        token_.clear();
        if (pos_ >= src_.size()) return;
        const std::size_t start = pos_;
        if (isDigit(src_[pos_])) {
            while (pos_ < src_.size() && (isDigit(src_[pos_]) || src_[pos_] == '.')) ++pos_;
        } else if (isWord(src_[pos_])) {
            while (pos_ < src_.size() && isWord(src_[pos_])) ++pos_;
        } else {
            ++pos_;
        }
        token_ = std::string(src_.substr(start, pos_ - start));
    }

    void expect(const char* text) {
        if (token_ != text) fail(std::string("expected '") + text + "', got '" + token_ + "'");
        next();
    }

    static int widthOf(const std::string& t) {
        if (t == "float") return 1;
        if (t == "vec2") return 2;
        if (t == "vec3") return 3;
        if (t == "vec4") return 4;
        return 0;
    }

    std::uint32_t newId() { return nextId_++; }

    std::uint32_t valueType(int width) {
        if (auto it = valueTypes_.find(width); it != valueTypes_.end()) return it->second;
        const std::uint32_t component = width == 1 ? 0 : valueType(1);
        const std::uint32_t id = newId();
        if (width == 1) emit(types_, 22, {id, 32});
        else emit(types_, 23, {id, component, static_cast<std::uint32_t>(width)});
        return valueTypes_[width] = id;
    }

    std::uint32_t declareVariable(int width, bool input) {
        const int storage = input ? 1 : 3;
        const std::uint32_t type = valueType(width);
        auto& pointer = pointerTypes_[{storage, width}];
        if (pointer == 0) {
            pointer = newId();
            emit(types_, 32, {pointer, static_cast<std::uint32_t>(storage), type});
        }
        const std::uint32_t id = newId();
        emit(types_, 59, {pointer, id, static_cast<std::uint32_t>(storage)});
        interface_.push_back(id);
        return id;
    }

    std::string identifier() {
        if (token_.empty() || isDigit(token_[0]) || !isWord(token_[0]) || widthOf(token_) != 0)
            fail("expected a name, got '" + token_ + "'");
        std::string name = token_;
        next();
        return name;
    }

    void declaration() {
        const bool input = token_ == "in";
        next();
        const int width = widthOf(token_);
        if (width == 0) fail("unknown type '" + token_ + "'");
        next();
        const std::string name = identifier();
        if (globals_.count(name)) fail("'" + name + "' is already declared");
        expect(":");
        if (token_.empty() || token_.size() > 2 || !isDigit(token_[0]) ||
            token_.find('.') != std::string::npos)
            fail("expected a location from 0 to 99");
        const auto location = static_cast<std::uint32_t>(std::stoul(token_));
        next();
        expect(";");
        if (!locations_.insert({input, location}).second) fail("location used twice");
        const std::uint32_t id = declareVariable(width, input);
        globals_[name] = {id, width, input};
        emit(decorations_, 71, {id, 30, location});
    }

    void statement() {
        const int declared = widthOf(token_);
        if (declared != 0) {
            next();
            const std::string name = identifier();
            if (globals_.count(name) || locals_.count(name)) fail("'" + name + "' is already declared");
            expect("=");
            const Value v = expression();
            if (v.width != declared) fail("type mismatch for '" + name + "'");
            locals_[name] = v;
        } else {
            const std::string name = identifier();
            expect("=");
            const Value v = expression();
            if (auto local = locals_.find(name); local != locals_.end()) {
                if (local->second.width != v.width) fail("type mismatch for '" + name + "'");
                local->second = v;
            } else {
                const auto global = globals_.find(name);
                if (global == globals_.end()) fail("unknown name '" + name + "'");
                if (global->second.input) fail("cannot write to input '" + name + "'");
                if (global->second.width != v.width) fail("type mismatch for '" + name + "'");
                emit(body_, 62, {global->second.id, v.id});
            }
        }
        expect(";");
    }

    Value operation(std::uint16_t op, int width, std::initializer_list<std::uint32_t> operands) {
        const std::uint32_t type = valueType(width);
        const std::uint32_t id = newId();
        Words args{type, id};
        args.insert(args.end(), operands);
        emit(body_, op, args);
        return {id, width};
    }

    Value expression() {
        Value left = term();
        while (token_ == "+" || token_ == "-") {
            const std::uint16_t op = token_ == "+" ? 129 : 131;
            next();
            const Value right = term();
            if (left.width != right.width) fail("operands of + or - must have the same type");
            left = operation(op, left.width, {left.id, right.id});
        }
        return left;
    }

    Value term() {
        Value left = unary();
        while (token_ == "*") {
            next();
            const Value right = unary();
            if (left.width == right.width) left = operation(133, left.width, {left.id, right.id});
            else if (right.width == 1) left = operation(142, left.width, {left.id, right.id});
            else if (left.width == 1) left = operation(142, right.width, {right.id, left.id});
            else fail("cannot multiply vectors of different sizes");
        }
        return left;
    }

    Value unary() {
        if (++depth_ > 128) fail("expression is nested too deeply");
        Value result{};
        if (token_ == "-") {
            next();
            const Value v = unary();
            result = operation(127, v.width, {v.id});
        } else {
            result = primary();
        }
        --depth_;
        return result;
    }

    Value constant(const std::string& text) {
        std::istringstream in(text);
        in.imbue(std::locale::classic());
        float f = 0.0f;
        in >> f;
        if (in.fail() || !in.eof() || !std::isfinite(f)) fail("bad number '" + text + "'");
        std::uint32_t bits = 0;
        std::memcpy(&bits, &f, sizeof bits);
        const std::uint32_t type = valueType(1);
        auto& id = constants_[bits];
        if (id == 0) {
            id = newId();
            emit(types_, 43, {type, id, bits});
        }
        return {id, 1};
    }

    Value primary() {
        if (token_.empty()) fail("unexpected end of file");
        if (isDigit(token_[0])) {
            const std::string text = token_;
            next();
            return constant(text);
        }
        if (token_ == "(") {
            next();
            const Value v = expression();
            expect(")");
            return v;
        }
        if (const int width = widthOf(token_); width != 0) {
            next();
            return constructor(width);
        }
        const std::string name = identifier();
        if (const auto local = locals_.find(name); local != locals_.end()) return local->second;
        const auto global = globals_.find(name);
        if (global == globals_.end()) fail("unknown name '" + name + "'");
        if (!global->second.input) fail("cannot read output '" + name + "'");
        return operation(61, global->second.width, {global->second.id});
    }

    Value constructor(int width) {
        expect("(");
        std::vector<Value> args{expression()};
        while (token_ == ",") {
            next();
            args.push_back(expression());
        }
        expect(")");
        if (args.size() == 1) {
            if (args[0].width == width) return args[0];
            if (args[0].width != 1) fail("wrong number of components");
            args.resize(static_cast<std::size_t>(width), args[0]);
        }
        int total = 0;
        Words ids;
        for (const Value& a : args) {
            total += a.width;
            ids.push_back(a.id);
        }
        if (total != width || width == 1) fail("wrong number of components");
        const std::uint32_t type = valueType(width);
        const std::uint32_t id = newId();
        Words operands{type, id};
        operands.insert(operands.end(), ids.begin(), ids.end());
        emit(body_, 80, operands);
        return {id, width};
    }
};

} // namespace

Result compile(std::string_view source, Stage stage) {
    Result result;
    try {
        result.spirv = Compiler(source, stage).run();
    } catch (const std::exception& e) {
        result.error = e.what();
    }
    return result;
}

} // namespace hg::elsl
