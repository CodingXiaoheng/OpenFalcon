// SPDX-License-Identifier: MIT
#pragma once

#include "jquick/jquick_abi.h"

#include <cstddef>
#include <initializer_list>
#include <map>
#include <string>
#include <vector>

namespace JQuick {

enum JsonParse {
    STANDARD = 0,
    COMMENTS = 1,
};

class JsonValue;

class Json final {
public:
    enum Type {
        NUL = 0,
        NUMBER = 1,
        BOOL = 2,
        STRING = 3,
        ARRAY = 4,
        OBJECT = 5,
    };

    typedef std::vector<Json> array;
    typedef std::map<std::string, Json> object;

    Json() noexcept;
    Json(std::nullptr_t) noexcept;
    Json(double value);
    Json(int value);
    Json(bool value);
    Json(const std::string &value);
    Json(std::string &&value);
    Json(const char *value);
    Json(const array &values);
    Json(array &&values);
    Json(const object &values);
    Json(object &&values);

    Json(const Json &other) = default;
    Json &operator=(const Json &other) = default;
    ~Json();

    Type type() const;

    bool is_null() const { return type() == NUL; }
    bool is_number() const { return type() == NUMBER; }
    bool is_bool() const { return type() == BOOL; }
    bool is_string() const { return type() == STRING; }
    bool is_array() const { return type() == ARRAY; }
    bool is_object() const { return type() == OBJECT; }

    double number_value() const;
    int int_value() const;
    bool bool_value() const;
    const std::string &string_value() const;
    const array &array_items() const;
    const object &object_items() const;

    const Json &operator[](size_t i) const;
    const Json &operator[](const std::string &key) const;

    void dump(std::string &out) const;
    std::string dump() const {
        std::string out;
        dump(out);
        return out;
    }

    static Json parse(const std::string &in,
                      std::string &err,
                      JsonParse strategy = STANDARD);
    static Json parse(const char *in,
                      std::string &err,
                      JsonParse strategy = STANDARD) {
        return parse(std::string(in ? in : ""), err, strategy);
    }

    static std::vector<Json> parse_multi(const std::string &in,
                                         std::string::size_type &parser_stop_pos,
                                         std::string &err,
                                         JsonParse strategy = STANDARD);

    bool operator==(const Json &rhs) const;
    bool operator<(const Json &rhs) const;
    bool operator!=(const Json &rhs) const { return !(*this == rhs); }
    bool operator<=(const Json &rhs) const { return !(rhs < *this); }
    bool operator>(const Json &rhs) const { return (rhs < *this); }
    bool operator>=(const Json &rhs) const { return !(*this < rhs); }

private:
    sp<JsonValue> m_ptr;
};

class JsonValue : public REF_BASE {
protected:
    friend class Json;
    friend class JsonInt;
    friend class JsonDouble;

    ~JsonValue() override;
    virtual Json::Type type() const = 0;
    virtual bool equals(const JsonValue *other) const = 0;
    virtual bool less(const JsonValue *other) const = 0;
    virtual void dump(std::string &out) const = 0;
    virtual double number_value() const;
    virtual int int_value() const;
    virtual bool bool_value() const;
    virtual const std::string &string_value() const;
    virtual const Json::array &array_items() const;
    virtual const Json &operator[](size_t i) const;
    virtual const Json::object &object_items() const;
    virtual const Json &operator[](const std::string &key) const;
};

static_assert(sizeof(Json) == sizeof(void *), "JQuick::Json ABI size must be 8 bytes on 64-bit");

} // namespace JQuick
