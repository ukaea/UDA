// The error and access logs hold text that the client chose. It is written on one line, otherwise as it is, and the
// fields themselves do not change.

#include <catch2/catch_test_macros.hpp>

#include <clientserver/errorLog.h>
#include <clientserver/initStructs.h>
#include <clientserver/logText.h>
#include <logging/accessLog.h>
#include <logging/logging.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>

namespace {

struct Records
{
    CLIENT_BLOCK client;
    REQUEST_BLOCK requests;
    REQUEST_DATA request;
    SERVER_BLOCK server;

    Records()
    {
        initClientBlock(&client, 11, "");
        initRequestBlock(&requests);
        initRequestData(&request);
        initServerBlock(&server, 11);
        requests.num_requests = 1;
        requests.requests = &request;
        set(client.uid, "uid");
        set(client.DOI, "doi");
        set(request.signal, "signal");
        set(request.tpass, "tpass");
        set(request.path, "path");
        set(request.file, "file");
        set(request.format, "format");
        set(request.archive, "archive");
        set(request.device_name, "device");
        set(request.server, "server");
        set(server.idamerrorstack.idamerror[0].location, "location");
        set(server.idamerrorstack.idamerror[0].msg, "message");
        server.idamerrorstack.nerrors = 1;
    }

    // Each field has text of its own, every kind of line end, a tab, a delete character, and UTF-8
    template <size_t N> static void set(char (&field)[N], const std::string& name)
    {
        snprintf(field, N, "%s", (name + "\r\n\t\v\f\x1b\x7f" "J\xc3\xb6rg").c_str());
    }
};

template <typename Write> std::string logged(LOG_LEVEL level, Write write)
{
    FILE* file = tmpfile();
    REQUIRE(file != nullptr);
    udaSetLogLevel(level);
    udaSetLogFile(level, file);
    write();
    udaSetLogFile(level, nullptr);
    udaSetLogLevel(UDA_LOG_NONE);
    std::string text(static_cast<size_t>(ftell(file)), '\0');
    rewind(file);
    REQUIRE(fread(&text[0], 1, text.size(), file) == text.size());
    fclose(file);
    return text;
}

void check(const std::string& text, int lines, std::initializer_list<const char*> names)
{
    CAPTURE(text);
    CHECK(std::count(text.begin(), text.end(), '\n') == lines);
    CHECK(std::none_of(text.begin(), text.end(), [](unsigned char c) { return (c < 0x20 && c != '\n') || c == 0x7f; }));
    for (const char* name : names) {
        CAPTURE(name);
        CHECK(text.find(std::string(name) + "       J\xc3\xb6rg") != std::string::npos);
    }
}

} // namespace

TEST_CASE("a record of the error log is one line", "[logging]")
{
    Records r;
    const CLIENT_BLOCK client = r.client;
    const REQUEST_DATA request = r.request;
    const std::string text =
        logged(UDA_LOG_ERROR, [&] { udaErrorLog(r.client, r.requests, &r.server.idamerrorstack); });
    check(text, 2, {"uid", "signal", "tpass", "path", "file", "format", "archive", "device", "server", "location", "message"});
    CHECK(memcmp(&client, &r.client, sizeof(client)) == 0);
    CHECK(memcmp(&request, &r.request, sizeof(request)) == 0);
}

TEST_CASE("a record of the access log is one line", "[logging]")
{
    Records r;
    udaAccessLog(1, r.client, r.requests, r.server, 0);
    const std::string text =
        logged(UDA_LOG_ACCESS, [&] { udaAccessLog(0, r.client, r.requests, r.server, 0); });
    check(text, 1, {"uid", "signal", "tpass", "path", "file", "format", "archive", "device", "server", "message", "doi"});
}

TEST_CASE("ordinary text is logged as it is", "[logging]")
{
    CHECK(uda::logText("") == "");
    CHECK(uda::logText("J\xc3\xb6rg ~!\"%s \xe6\x97\xa5\xe6\x9c\xac") == "J\xc3\xb6rg ~!\"%s \xe6\x97\xa5\xe6\x9c\xac");
}
