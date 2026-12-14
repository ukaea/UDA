#ifndef UDA_WRAPPERS_CPP_ARRAY_H
#define UDA_WRAPPERS_CPP_ARRAY_H

#include <cstring>
#include <type_traits>
#include <vector>
#include <boost/any.hpp>
#include "export.hpp"

#include "dim.hpp"
#include "data.hpp"

#if defined(_WIN32)
#  if !defined(__GNUC__)
#    pragma warning(push)
#    pragma warning(disable: 4251)
#  endif
#endif

namespace uda {

class Client;
class Result;

class UDA_CXX_API Array : public Data {
public:
    template <typename T>
    Array(T* data, const uda::Result* result)
            : Data(false)
            , data_(data)
            , result_(result)
            , dims_loaded_(false)
            , dims_()
            , type_(&typeid(T))
            , raw_data_(reinterpret_cast<unsigned char*>(data))
            , data_size_(sizeof(T))
    {}

    template <typename T>
    Array(T* data, std::vector<uda::Dim> dims)
            : Data(false)
            , data_(data)
            , result_(nullptr)
            , dims_loaded_(true)
            , dims_(std::move(dims))
            , type_(&typeid(T))
            , raw_data_(reinterpret_cast<unsigned char*>(data))
            , data_size_(sizeof(T))
    {}

    Array(const Array& other) = default;
    Array& operator=(const Array& other) = default;

    std::size_t size() const override;

    const std::type_info& type() const override
    {
        return *type_;
    }

    // T must be the type the data is stored as (see type()): anything else fails the any_cast at run time
    template <typename T>
    std::vector<T> as() const
    {
        std::vector<T> out;
        // std::vector<bool> is bit-packed and has no data(): bool is copied element by element, like non-trivial types
        copy_elements(out, boost::any_cast<T*>(data_), size(),
                      std::integral_constant<bool, std::is_trivially_copyable<T>::value && !std::is_same<T, bool>::value>());
        return out;
    }

    const std::vector<std::size_t> shape() const;

    const std::vector<Dim>& dims() const;

    static Array Null;

    const unsigned char* byte_data() const override
    {
        return raw_data_;
    }

    std::size_t byte_length() const override
    {
        return data_size_ * size();
    }

private:
    friend class uda::Client;

    // The data may come from packed structure members that are not aligned for T, so trivially copyable
    // elements are copied as bytes rather than read through a typed pointer. Other types, such as
    // std::string, must be copied element by element.
    template <typename T>
    static void copy_elements(std::vector<T>& out, const T* data, std::size_t count, std::true_type)
    {
        out.resize(count);
        if (count > 0) {
            memcpy(static_cast<void*>(out.data()), static_cast<const void*>(data), count * sizeof(T));
        }
    }

    template <typename T>
    static void copy_elements(std::vector<T>& out, const T* data, std::size_t count, std::false_type)
    {
        out.assign(data, data + count);
    }

    explicit Array() noexcept
            : Data(true)
            , data_()
            , result_(nullptr)
            , dims_loaded_(true)
            , type_(&typeid(void))
            , raw_data_{}
            , data_size_(0)
    {}

    boost::any data_;
    const uda::Result* result_;
    bool dims_loaded_;
    mutable std::vector<Dim> dims_;
    const std::type_info* type_;
    const unsigned char* raw_data_;
    std::size_t data_size_;
};

}

#if defined(_WIN32) && !defined(__GNUC__)
#  pragma warning(pop)
#endif

#endif // UDA_WRAPPERS_CPP_ARRAY_H
