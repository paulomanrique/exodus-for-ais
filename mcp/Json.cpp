#include "Json.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ExodusMcp {

namespace {

// A shared null used as the result of every failed lookup, so that the accessors can
// return a reference without the caller having to own a value.
const Json& NullValue()
{
	static const Json value;
	return value;
}

//----------------------------------------------------------------------------------------------------------------------
const std::string& EmptyString()
{
	static const std::string value;
	return value;
}

//----------------------------------------------------------------------------------------------------------------------
// Appends a Unicode code point to a UTF-8 string. Anything outside the Unicode range, and
// any unpaired surrogate, is replaced rather than dropped, so that a malformed escape in
// an incoming request cannot produce invalid UTF-8 in a later response.
void AppendCodePointAsUTF8(unsigned int codePoint, std::string& output)
{
	if ((codePoint > 0x10FFFF) || ((codePoint >= 0xD800) && (codePoint <= 0xDFFF)))
	{
		codePoint = 0xFFFD;
	}
	if (codePoint < 0x80)
	{
		output += (char)codePoint;
	}
	else if (codePoint < 0x800)
	{
		output += (char)(0xC0 | (codePoint >> 6));
		output += (char)(0x80 | (codePoint & 0x3F));
	}
	else if (codePoint < 0x10000)
	{
		output += (char)(0xE0 | (codePoint >> 12));
		output += (char)(0x80 | ((codePoint >> 6) & 0x3F));
		output += (char)(0x80 | (codePoint & 0x3F));
	}
	else
	{
		output += (char)(0xF0 | (codePoint >> 18));
		output += (char)(0x80 | ((codePoint >> 12) & 0x3F));
		output += (char)(0x80 | ((codePoint >> 6) & 0x3F));
		output += (char)(0x80 | (codePoint & 0x3F));
	}
}

//----------------------------------------------------------------------------------------------------------------------
// The parser. A straightforward recursive descent over the UTF-8 byte sequence. Depth is
// bounded so that a hostile or accidental deeply nested document cannot exhaust the stack.
class Parser
{
public:
	Parser(const std::string& text)
	:_text(text), _pos(0)
	{ }

	bool ParseDocument(Json& result)
	{
		SkipWhitespace();
		if (!ParseValue(result, 0))
		{
			return false;
		}
		SkipWhitespace();
		if (_pos != _text.size())
		{
			return Fail("trailing content after the end of the document");
		}
		return true;
	}

	const std::string& GetErrorMessage() const
	{
		return _errorMessage;
	}

private:
	static const unsigned int MaximumDepth = 96;

	bool Fail(const std::string& message)
	{
		if (_errorMessage.empty())
		{
			char positionText[32];
			std::snprintf(positionText, sizeof(positionText), "%zu", _pos);
			_errorMessage = message + " at offset " + positionText;
		}
		return false;
	}

	void SkipWhitespace()
	{
		while (_pos < _text.size())
		{
			char nextChar = _text[_pos];
			if ((nextChar != ' ') && (nextChar != '\t') && (nextChar != '\n') && (nextChar != '\r'))
			{
				return;
			}
			++_pos;
		}
	}

	bool AtEnd() const
	{
		return _pos >= _text.size();
	}

	bool Literal(const char* text)
	{
		size_t length = std::strlen(text);
		if ((_text.size() - _pos) < length)
		{
			return false;
		}
		if (_text.compare(_pos, length, text) != 0)
		{
			return false;
		}
		_pos += length;
		return true;
	}

	bool ParseValue(Json& result, unsigned int depth)
	{
		if (depth > MaximumDepth)
		{
			return Fail("nesting is too deep");
		}
		if (AtEnd())
		{
			return Fail("unexpected end of document");
		}
		switch (_text[_pos])
		{
		case 'n':
			if (!Literal("null")) { return Fail("invalid literal"); }
			result = Json();
			return true;
		case 't':
			if (!Literal("true")) { return Fail("invalid literal"); }
			result = Json(true);
			return true;
		case 'f':
			if (!Literal("false")) { return Fail("invalid literal"); }
			result = Json(false);
			return true;
		case '"':
			return ParseString(result);
		case '[':
			return ParseArray(result, depth);
		case '{':
			return ParseObject(result, depth);
		default:
			return ParseNumber(result);
		}
	}

	bool ParseString(Json& result)
	{
		std::string value;
		if (!ParseStringRaw(value))
		{
			return false;
		}
		result = Json(std::move(value));
		return true;
	}

	bool ParseStringRaw(std::string& value)
	{
		if (AtEnd() || (_text[_pos] != '"'))
		{
			return Fail("expected a string");
		}
		++_pos;
		while (true)
		{
			if (AtEnd())
			{
				return Fail("unterminated string");
			}
			char nextChar = _text[_pos];
			if (nextChar == '"')
			{
				++_pos;
				return true;
			}
			if (nextChar != '\\')
			{
				// Control characters are not permitted unescaped inside a JSON string.
				if ((unsigned char)nextChar < 0x20)
				{
					return Fail("unescaped control character in string");
				}
				value += nextChar;
				++_pos;
				continue;
			}

			++_pos;
			if (AtEnd())
			{
				return Fail("unterminated escape sequence");
			}
			char escapeChar = _text[_pos++];
			switch (escapeChar)
			{
			case '"':  value += '"';  break;
			case '\\': value += '\\'; break;
			case '/':  value += '/';  break;
			case 'b':  value += '\b'; break;
			case 'f':  value += '\f'; break;
			case 'n':  value += '\n'; break;
			case 'r':  value += '\r'; break;
			case 't':  value += '\t'; break;
			case 'u':{
				unsigned int codeUnit = 0;
				if (!ParseHex4(codeUnit))
				{
					return false;
				}
				// Recombine a surrogate pair when the low surrogate follows immediately.
				// A lone surrogate falls through to AppendCodePointAsUTF8, which replaces
				// it.
				if ((codeUnit >= 0xD800) && (codeUnit <= 0xDBFF) && ((_pos + 1) < _text.size()) && (_text[_pos] == '\\') && (_text[_pos + 1] == 'u'))
				{
					size_t savedPos = _pos;
					_pos += 2;
					unsigned int lowCodeUnit = 0;
					if (ParseHex4(lowCodeUnit) && (lowCodeUnit >= 0xDC00) && (lowCodeUnit <= 0xDFFF))
					{
						unsigned int codePoint = 0x10000 + (((codeUnit - 0xD800) << 10) | (lowCodeUnit - 0xDC00));
						AppendCodePointAsUTF8(codePoint, value);
						break;
					}
					_pos = savedPos;
				}
				AppendCodePointAsUTF8(codeUnit, value);
				break;}
			default:
				return Fail("unrecognized escape sequence");
			}
		}
	}

	bool ParseHex4(unsigned int& value)
	{
		if ((_text.size() - _pos) < 4)
		{
			return Fail("truncated unicode escape");
		}
		value = 0;
		for (unsigned int i = 0; i < 4; ++i)
		{
			char nextChar = _text[_pos++];
			unsigned int digit;
			if ((nextChar >= '0') && (nextChar <= '9')) { digit = (unsigned int)(nextChar - '0'); }
			else if ((nextChar >= 'a') && (nextChar <= 'f')) { digit = (unsigned int)(nextChar - 'a') + 10; }
			else if ((nextChar >= 'A') && (nextChar <= 'F')) { digit = (unsigned int)(nextChar - 'A') + 10; }
			else { return Fail("invalid unicode escape"); }
			value = (value << 4) | digit;
		}
		return true;
	}

	bool ParseNumber(Json& result)
	{
		size_t startPos = _pos;
		if (!AtEnd() && (_text[_pos] == '-'))
		{
			++_pos;
		}
		size_t integerDigitStart = _pos;
		while (!AtEnd() && (_text[_pos] >= '0') && (_text[_pos] <= '9'))
		{
			++_pos;
		}
		if (_pos == integerDigitStart)
		{
			return Fail("expected a value");
		}
		// JSON forbids a leading zero on a multi-digit integer part. Accepting it would
		// silently reinterpret an octal-looking address such as 010 as decimal 10, so it is
		// rejected rather than guessed at.
		if ((_text[integerDigitStart] == '0') && ((_pos - integerDigitStart) > 1))
		{
			return Fail("a number may not have a leading zero");
		}

		bool isReal = false;
		if (!AtEnd() && (_text[_pos] == '.'))
		{
			isReal = true;
			++_pos;
			size_t fractionDigitStart = _pos;
			while (!AtEnd() && (_text[_pos] >= '0') && (_text[_pos] <= '9'))
			{
				++_pos;
			}
			if (_pos == fractionDigitStart)
			{
				return Fail("expected digits after the decimal point");
			}
		}
		if (!AtEnd() && ((_text[_pos] == 'e') || (_text[_pos] == 'E')))
		{
			isReal = true;
			++_pos;
			if (!AtEnd() && ((_text[_pos] == '+') || (_text[_pos] == '-')))
			{
				++_pos;
			}
			size_t exponentDigitStart = _pos;
			while (!AtEnd() && (_text[_pos] >= '0') && (_text[_pos] <= '9'))
			{
				++_pos;
			}
			if (_pos == exponentDigitStart)
			{
				return Fail("expected digits in the exponent");
			}
		}

		std::string numberText = _text.substr(startPos, _pos - startPos);
		if (!isReal)
		{
			// An integer that will not fit in an int64_t is kept as a double rather than
			// being rejected, since the alternative is failing an otherwise valid document.
			errno = 0;
			char* parseEnd = 0;
			long long integerValue = std::strtoll(numberText.c_str(), &parseEnd, 10);
			if ((errno != ERANGE) && (parseEnd == (numberText.c_str() + numberText.size())))
			{
				result = Json(integerValue);
				return true;
			}
		}
		result = Json(std::strtod(numberText.c_str(), 0));
		return true;
	}

	bool ParseArray(Json& result, unsigned int depth)
	{
		++_pos;
		result = Json::MakeArray();
		SkipWhitespace();
		if (!AtEnd() && (_text[_pos] == ']'))
		{
			++_pos;
			return true;
		}
		while (true)
		{
			SkipWhitespace();
			Json element;
			if (!ParseValue(element, depth + 1))
			{
				return false;
			}
			result.Push(std::move(element));
			SkipWhitespace();
			if (AtEnd())
			{
				return Fail("unterminated array");
			}
			char nextChar = _text[_pos++];
			if (nextChar == ']')
			{
				return true;
			}
			if (nextChar != ',')
			{
				return Fail("expected a comma or a closing bracket");
			}
		}
	}

	bool ParseObject(Json& result, unsigned int depth)
	{
		++_pos;
		result = Json::MakeObject();
		SkipWhitespace();
		if (!AtEnd() && (_text[_pos] == '}'))
		{
			++_pos;
			return true;
		}
		while (true)
		{
			SkipWhitespace();
			std::string key;
			if (!ParseStringRaw(key))
			{
				return false;
			}
			SkipWhitespace();
			if (AtEnd() || (_text[_pos] != ':'))
			{
				return Fail("expected a colon");
			}
			++_pos;
			SkipWhitespace();
			Json value;
			if (!ParseValue(value, depth + 1))
			{
				return false;
			}
			result.Set(key, std::move(value));
			SkipWhitespace();
			if (AtEnd())
			{
				return Fail("unterminated object");
			}
			char nextChar = _text[_pos++];
			if (nextChar == '}')
			{
				return true;
			}
			if (nextChar != ',')
			{
				return Fail("expected a comma or a closing brace");
			}
		}
	}

private:
	const std::string& _text;
	size_t _pos;
	std::string _errorMessage;
};

} // namespace

//----------------------------------------------------------------------------------------------------------------------
// Constructors
//----------------------------------------------------------------------------------------------------------------------
Json::Json()
:_type(Type::Null), _boolValue(false), _integerValue(0), _realValue(0.0)
{ }

//----------------------------------------------------------------------------------------------------------------------
Json::Json(std::nullptr_t)
:Json()
{ }

//----------------------------------------------------------------------------------------------------------------------
Json::Json(bool value)
:_type(Type::Bool), _boolValue(value), _integerValue(0), _realValue(0.0)
{ }

//----------------------------------------------------------------------------------------------------------------------
Json::Json(int value)
:_type(Type::Integer), _boolValue(false), _integerValue((long long)value), _realValue(0.0)
{ }

//----------------------------------------------------------------------------------------------------------------------
Json::Json(unsigned int value)
:_type(Type::Integer), _boolValue(false), _integerValue((long long)value), _realValue(0.0)
{ }

//----------------------------------------------------------------------------------------------------------------------
Json::Json(long value)
:_type(Type::Integer), _boolValue(false), _integerValue((long long)value), _realValue(0.0)
{ }

//----------------------------------------------------------------------------------------------------------------------
Json::Json(unsigned long value)
:_type(Type::Integer), _boolValue(false), _integerValue((long long)value), _realValue(0.0)
{ }

//----------------------------------------------------------------------------------------------------------------------
Json::Json(long long value)
:_type(Type::Integer), _boolValue(false), _integerValue(value), _realValue(0.0)
{ }

//----------------------------------------------------------------------------------------------------------------------
Json::Json(unsigned long long value)
:_type(Type::Integer), _boolValue(false), _integerValue((long long)value), _realValue(0.0)
{ }

//----------------------------------------------------------------------------------------------------------------------
Json::Json(double value)
:_type(Type::Real), _boolValue(false), _integerValue(0), _realValue(value)
{ }

//----------------------------------------------------------------------------------------------------------------------
Json::Json(const char* value)
:_type(Type::String), _boolValue(false), _integerValue(0), _realValue(0.0), _stringValue((value != 0)? value: "")
{ }

//----------------------------------------------------------------------------------------------------------------------
Json::Json(std::string value)
:_type(Type::String), _boolValue(false), _integerValue(0), _realValue(0.0), _stringValue(std::move(value))
{ }

//----------------------------------------------------------------------------------------------------------------------
// Factory functions
//----------------------------------------------------------------------------------------------------------------------
Json Json::MakeArray()
{
	Json result;
	result._type = Type::Array;
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
Json Json::MakeObject()
{
	Json result;
	result._type = Type::Object;
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// Type functions
//----------------------------------------------------------------------------------------------------------------------
Json::Type Json::GetType() const   { return _type; }
bool Json::IsNull() const          { return _type == Type::Null; }
bool Json::IsBool() const          { return _type == Type::Bool; }
bool Json::IsNumber() const        { return (_type == Type::Integer) || (_type == Type::Real); }
bool Json::IsString() const        { return _type == Type::String; }
bool Json::IsArray() const         { return _type == Type::Array; }
bool Json::IsObject() const        { return _type == Type::Object; }

//----------------------------------------------------------------------------------------------------------------------
// Scalar accessors
//----------------------------------------------------------------------------------------------------------------------
bool Json::AsBool(bool defaultValue) const
{
	return (_type == Type::Bool)? _boolValue: defaultValue;
}

//----------------------------------------------------------------------------------------------------------------------
long long Json::AsInteger(long long defaultValue) const
{
	if (_type == Type::Integer)
	{
		return _integerValue;
	}
	if (_type == Type::Real)
	{
		return (long long)_realValue;
	}
	return defaultValue;
}

//----------------------------------------------------------------------------------------------------------------------
double Json::AsReal(double defaultValue) const
{
	if (_type == Type::Real)
	{
		return _realValue;
	}
	if (_type == Type::Integer)
	{
		return (double)_integerValue;
	}
	return defaultValue;
}

//----------------------------------------------------------------------------------------------------------------------
const std::string& Json::AsString() const
{
	return (_type == Type::String)? _stringValue: EmptyString();
}

//----------------------------------------------------------------------------------------------------------------------
std::string Json::AsString(const std::string& defaultValue) const
{
	return (_type == Type::String)? _stringValue: defaultValue;
}

//----------------------------------------------------------------------------------------------------------------------
// Array functions
//----------------------------------------------------------------------------------------------------------------------
size_t Json::Size() const
{
	if (_type == Type::Array)
	{
		return _arrayValue.size();
	}
	if (_type == Type::Object)
	{
		return _objectValue.size();
	}
	return 0;
}

//----------------------------------------------------------------------------------------------------------------------
const Json& Json::operator[](size_t index) const
{
	if ((_type != Type::Array) || (index >= _arrayValue.size()))
	{
		return NullValue();
	}
	return _arrayValue[index];
}

//----------------------------------------------------------------------------------------------------------------------
void Json::Push(Json value)
{
	if (_type != Type::Array)
	{
		_type = Type::Array;
		_arrayValue.clear();
	}
	_arrayValue.push_back(std::move(value));
}

//----------------------------------------------------------------------------------------------------------------------
// Object functions
//----------------------------------------------------------------------------------------------------------------------
bool Json::Has(const std::string& key) const
{
	if (_type != Type::Object)
	{
		return false;
	}
	for (const std::pair<std::string, Json>& member : _objectValue)
	{
		if (member.first == key)
		{
			return true;
		}
	}
	return false;
}

//----------------------------------------------------------------------------------------------------------------------
const Json& Json::operator[](const std::string& key) const
{
	if (_type == Type::Object)
	{
		for (const std::pair<std::string, Json>& member : _objectValue)
		{
			if (member.first == key)
			{
				return member.second;
			}
		}
	}
	return NullValue();
}

//----------------------------------------------------------------------------------------------------------------------
void Json::Set(const std::string& key, Json value)
{
	if (_type != Type::Object)
	{
		_type = Type::Object;
		_objectValue.clear();
	}
	for (std::pair<std::string, Json>& member : _objectValue)
	{
		if (member.first == key)
		{
			member.second = std::move(value);
			return;
		}
	}
	_objectValue.emplace_back(key, std::move(value));
}

//----------------------------------------------------------------------------------------------------------------------
const Json::Object& Json::Members() const
{
	static const Object emptyObject;
	return (_type == Type::Object)? _objectValue: emptyObject;
}

//----------------------------------------------------------------------------------------------------------------------
// Serialization functions
//----------------------------------------------------------------------------------------------------------------------
void Json::SerializeString(const std::string& value, std::string& output)
{
	output += '"';
	for (char rawChar : value)
	{
		unsigned char nextChar = (unsigned char)rawChar;
		switch (nextChar)
		{
		case '"':  output += "\\\""; break;
		case '\\': output += "\\\\"; break;
		case '\b': output += "\\b";  break;
		case '\f': output += "\\f";  break;
		case '\n': output += "\\n";  break;
		case '\r': output += "\\r";  break;
		case '\t': output += "\\t";  break;
		default:
			if (nextChar < 0x20)
			{
				char escapeText[8];
				std::snprintf(escapeText, sizeof(escapeText), "\\u%04X", (unsigned int)nextChar);
				output += escapeText;
			}
			else
			{
				// Bytes at or above 0x20 are passed through unchanged. Every string that
				// reaches here came either from TextCodec, which emits well formed UTF-8,
				// or from the parser, which validates escapes, so no re-validation is done.
				output += rawChar;
			}
			break;
		}
	}
	output += '"';
}

//----------------------------------------------------------------------------------------------------------------------
void Json::SerializeInternal(std::string& output, bool pretty, unsigned int depth) const
{
	std::string separator = pretty? ",\n": ",";
	std::string colon = pretty? ": ": ":";
	std::string indent = pretty? std::string((size_t)(depth + 1) * 2, ' '): std::string();
	std::string closingIndent = pretty? std::string((size_t)depth * 2, ' '): std::string();
	std::string openingSuffix = pretty? "\n": "";

	switch (_type)
	{
	case Type::Null:
		output += "null";
		break;
	case Type::Bool:
		output += _boolValue? "true": "false";
		break;
	case Type::Integer:{
		char numberText[32];
		std::snprintf(numberText, sizeof(numberText), "%lld", _integerValue);
		output += numberText;
		break;}
	case Type::Real:{
		// JSON has no representation for a non-finite number. Emitting null is the
		// conventional substitute, and is preferable to producing a document the client
		// cannot parse.
		if (!std::isfinite(_realValue))
		{
			output += "null";
			break;
		}
		char numberText[40];
		std::snprintf(numberText, sizeof(numberText), "%.17g", _realValue);
		output += numberText;
		break;}
	case Type::String:
		SerializeString(_stringValue, output);
		break;
	case Type::Array:{
		if (_arrayValue.empty())
		{
			output += "[]";
			break;
		}
		output += '[';
		output += openingSuffix;
		bool firstElement = true;
		for (const Json& element : _arrayValue)
		{
			if (!firstElement)
			{
				output += separator;
			}
			firstElement = false;
			output += indent;
			element.SerializeInternal(output, pretty, depth + 1);
		}
		output += openingSuffix;
		output += closingIndent;
		output += ']';
		break;}
	case Type::Object:{
		if (_objectValue.empty())
		{
			output += "{}";
			break;
		}
		output += '{';
		output += openingSuffix;
		bool firstMember = true;
		for (const std::pair<std::string, Json>& member : _objectValue)
		{
			if (!firstMember)
			{
				output += separator;
			}
			firstMember = false;
			output += indent;
			SerializeString(member.first, output);
			output += colon;
			member.second.SerializeInternal(output, pretty, depth + 1);
		}
		output += openingSuffix;
		output += closingIndent;
		output += '}';
		break;}
	}
}

//----------------------------------------------------------------------------------------------------------------------
std::string Json::Serialize() const
{
	std::string output;
	SerializeInternal(output, false, 0);
	return output;
}

//----------------------------------------------------------------------------------------------------------------------
std::string Json::SerializePretty(unsigned int indent) const
{
	std::string output;
	SerializeInternal(output, true, indent);
	return output;
}

//----------------------------------------------------------------------------------------------------------------------
// Parsing functions
//----------------------------------------------------------------------------------------------------------------------
bool Json::Parse(const std::string& text, Json& result, std::string& errorMessage)
{
	Parser parser(text);
	Json parsedValue;
	if (!parser.ParseDocument(parsedValue))
	{
		errorMessage = parser.GetErrorMessage();
		result = Json();
		return false;
	}
	result = std::move(parsedValue);
	errorMessage.clear();
	return true;
}

} // namespace ExodusMcp
