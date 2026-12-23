#pragma once

// A small JSON reader and writer for the libwarpzone C API, which passes
// accounts, settings, launch arguments and sync reports as JSON text.
// Enough for well-formed library output; malformed text yields a null value.

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace devilution::wzjson {

struct Value {
	enum class Type : uint8_t { Null,
		Bool,
		Number,
		String,
		Array,
		Object };
	Type type = Type::Null;
	bool boolean = false;
	double number = 0;
	std::string string;
	std::vector<Value> array;
	std::map<std::string, Value, std::less<>> object;

	bool isNull() const { return type == Type::Null; }
	bool isString() const { return type == Type::String; }
	bool isArray() const { return type == Type::Array; }
	bool isObject() const { return type == Type::Object; }

	/** @brief Member of an object, or a shared null value. */
	const Value &operator[](std::string_view key) const;
	const Value &operator[](size_t index) const;
	size_t size() const { return type == Type::Array ? array.size() : object.size(); }

	std::string str(std::string_view fallback = {}) const { return type == Type::String ? string : std::string(fallback); }
	double num(double fallback = 0) const { return type == Type::Number ? number : fallback; }
	bool truthy() const { return type == Type::Bool ? boolean : false; }

	static Value Str(std::string s)
	{
		Value v;
		v.type = Type::String;
		v.string = std::move(s);
		return v;
	}
	static Value Num(double n)
	{
		Value v;
		v.type = Type::Number;
		v.number = n;
		return v;
	}
	static Value Bool(bool b)
	{
		Value v;
		v.type = Type::Bool;
		v.boolean = b;
		return v;
	}
	static Value Arr()
	{
		Value v;
		v.type = Type::Array;
		return v;
	}
	static Value Obj()
	{
		Value v;
		v.type = Type::Object;
		return v;
	}
	Value &set(std::string key, Value v)
	{
		type = Type::Object;
		object[std::move(key)] = std::move(v);
		return *this;
	}
	Value &push(Value v)
	{
		type = Type::Array;
		array.push_back(std::move(v));
		return *this;
	}
};

Value Parse(std::string_view text);
std::string Write(const Value &value);
/** @brief A JSON string literal, quotes included. */
std::string Quote(std::string_view text);

} // namespace devilution::wzjson
