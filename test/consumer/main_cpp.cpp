#include <UDA.hpp>
#include <signal.hpp>
#include <client/udaClient.h>
#include <cstdio>
#include <string>
#include <vector>

// Compile check only: Array::as<T>() must instantiate for these element types (bool once failed, because
// std::vector<bool> has no data()). Nothing here runs: there is no Array without a server.
template std::vector<bool> uda::Array::as<bool>() const;
template std::vector<int> uda::Array::as<int>() const;
template std::vector<std::string> uda::Array::as<std::string>() const;

int main(int argc, char** argv)
{
    uda::Client client;
    if (argc == 3)
        client.get(argv[1], argv[2]);
    const char* version = getUdaBuildVersion();
    if (!version || !*version)
        return 1;
    std::puts(version);
    return 0;
}
