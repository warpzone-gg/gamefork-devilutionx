#include "warpzone/wzjson.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace devilution::wzjson {

namespace {

const Value NullValue {};

struct Parser {
	std::string_view text;
	size_t pos = 0;
	bool failed = false;

	void skipSpace()
	{
		while (pos < text.size() && (text[pos] == ' ' || text[pos] == '\n' || text[pos] == '\r' || text[pos] == '\t'))
			pos++;
	}

	bool consume(char c)
	{
		skipSpace();
		if (pos < text.size() && text[pos] == c) {
			pos++;
			return true;
		}
		return false;
	}

	bool literal(std::string_view word)
	{
		if (text.substr(pos, word.size()) != word)
			return false;
		pos += word.size();
		return true;
	}

	static void appendUtf8(std::string &out, uint32_t cp)
	{
		if (cp < 0x80) {
			out += static_cast<char>(cp);
		} else if (cp < 0x800) {
			out += static_cast<char>(0xC0 | (cp >> 6));
			out += static_cast<char>(0x80 | (cp & 0x3F));
		} else if (cp < 0x10000) {
			out += static_cast<char>(0xE0 | (cp >> 12));
			out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
			out += static_cast<char>(0x80 | (cp & 0x3F));
		} else {
			out += static_cast<char>(0xF0 | (cp >> 18));
			out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
			out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
			out += static_cast<char>(0x80 | (cp & 0x3F));
		}
	}

	uint32_t hex4()
	{
		if (pos + 4 > text.size()) {
			failed = true;
			return 0;
		}
		uint32_t v = 0;
		for (int i = 0; i < 4; i++) {
			const char c = text[pos++];
			v <<= 4;
			if (c >= '0' && c <= '9')
				v |= c - '0';
			else if (c >= 'a' && c <= 'f')
				v |= c - 'a' + 10;
			else if (c >= 'A' && c <= 'F')
				v |= c - 'A' + 10;
			else
				failed = true;
		}
		return v;
	}

	std::string parseString()
	{
		std::string out;
		pos++; // opening quote
		while (pos < text.size()) {
			const char c = text[pos++];
			if (c == '"')
				return out;
			if (c != '\\') {
				out += c;
				continue;
			}
			if (pos >= text.size())
				break;
			const char e = text[pos++];
			switch (e) {
			case 'n': out += '\n'; break;
			case 't': out += '\t'; break;
			case 'r': out += '\r'; break;
			case 'b': out += '\b'; break;
			case 'f': out += '\f'; break;
			case 'u': {
				uint32_t cp = hex4();
				if (cp >= 0xD800 && cp < 0xDC00 && text.substr(pos, 2) == "\\u") {
					pos += 2;
					const uint32_t low = hex4();
					cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
				}
				appendUtf8(out, cp);
				break;
			}
			default: out += e; break;
			}
		}
		failed = true;
		return out;
	}

	Value parseValue(int depth)
	{
		skipSpace();
		if (pos >= text.size() || depth > 64) {
			failed = true;
			return {};
		}
		const char c = text[pos];
		if (c == '"')
			return Value::Str(parseString());
		if (c == '{') {
			pos++;
			Value obj = Value::Obj();
			if (consume('}'))
				return obj;
			do {
				skipSpace();
				if (pos >= text.size() || text[pos] != '"') {
					failed = true;
					return {};
				}
				std::string key = parseString();
				if (!consume(':')) {
					failed = true;
					return {};
				}
				obj.object[std::move(key)] = parseValue(depth + 1);
				if (failed)
					return {};
			} while (consume(','));
			if (!consume('}'))
				failed = true;
			return obj;
		}
		if (c == '[') {
			pos++;
			Value arr = Value::Arr();
			if (consume(']'))
				return arr;
			do {
				arr.array.push_back(parseValue(depth + 1));
				if (failed)
					return {};
			} while (consume(','));
			if (!consume(']'))
				failed = true;
			return arr;
		}
		if (literal("true"))
			return Value::Bool(true);
		if (literal("false"))
			return Value::Bool(false);
		if (literal("null"))
			return {};
		const std::string number(text.substr(pos, std::min<size_t>(text.size() - pos, 64)));
		char *end = nullptr;
		const double n = std::strtod(number.c_str(), &end);
		if (end == number.c_str()) {
			failed = true;
			return {};
		}
		pos += static_cast<size_t>(end - number.c_str());
		return Value::Num(n);
	}
};

void WriteTo(std::string &out, const Value &v)
{
	switch (v.type) {
	case Value::Type::Null: out += "null"; break;
	case Value::Type::Bool: out += v.boolean ? "true" : "false"; break;
	case Value::Type::Number: {
		char buf[32];
		if (std::floor(v.number) == v.number && std::fabs(v.number) < 1e15)
			std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(v.number));
		else
			std::snprintf(buf, sizeof(buf), "%.17g", v.number);
		out += buf;
		break;
	}
	case Value::Type::String: out += Quote(v.string); break;
	case Value::Type::Array: {
		out += '[';
		for (size_t i = 0; i < v.array.size(); i++) {
			if (i != 0)
				out += ',';
			WriteTo(out, v.array[i]);
		}
		out += ']';
		break;
	}
	case Value::Type::Object: {
		out += '{';
		bool first = true;
		for (const auto &[key, member] : v.object) {
			if (!first)
				out += ',';
			first = false;
			out += Quote(key);
			out += ':';
			WriteTo(out, member);
		}
		out += '}';
		break;
	}
	}
}

} // namespace

const Value &Value::operator[](std::string_view key) const
{
	if (type != Type::Object)
		return NullValue;
	const auto it = object.find(key);
	return it != object.end() ? it->second : NullValue;
}

const Value &Value::operator[](size_t index) const
{
	if (type != Type::Array || index >= array.size())
		return NullValue;
	return array[index];
}

Value Parse(std::string_view text)
{
	Parser parser { text };
	Value v = parser.parseValue(0);
	if (parser.failed)
		return {};
	return v;
}

std::string Write(const Value &value)
{
	std::string out;
	WriteTo(out, value);
	return out;
}

std::string Quote(std::string_view text)
{
	std::string out = "\"";
	for (const char c : text) {
		switch (c) {
		case '"': out += "\\\""; break;
		case '\\': out += "\\\\"; break;
		case '\n': out += "\\n"; break;
		case '\r': out += "\\r"; break;
		case '\t': out += "\\t"; break;
		default:
			if (static_cast<unsigned char>(c) < 0x20) {
				char buf[8];
				std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
				out += buf;
			} else {
				out += c;
			}
		}
	}
	out += '"';
	return out;
}

} // namespace devilution::wzjson
