#ifndef UDA_TEST_EXPAND_ENVIRONMENT_CASES_H
#define UDA_TEST_EXPAND_ENVIRONMENT_CASES_H

// Server-side expansion of $NAME in a request path: the inputs whose result is the same in 2.9.3 and now. Shared by the
// unit test and by the stand-alone program that runs the same table against the 2.9.3 routine.
//
// The variables are set by the caller before the table is run:
//   UDA_EXPTEST_ABS     = /data/root         absolute value, no trailing slash
//   UDA_EXPTEST_SLASH   = /data/root/        absolute value with a trailing slash
//   UDA_EXPTEST_REL     = relative/dir       relative value
//   UDA_EXPTEST_EMPTY   =                    set, empty
//   UDA_EXPTEST_N1_x2   = /n/one             name with digits and underscores
//   UDA_EXPTEST_UNSET                        not in the environment

struct ExpandCase {
    const char* label;
    const char* input;
    const char* expected;
};

static const char* const expand_test_environment[][2] = {
    {"UDA_EXPTEST_ABS", "/data/root"},   {"UDA_EXPTEST_SLASH", "/data/root/"}, {"UDA_EXPTEST_REL", "relative/dir"},
    {"UDA_EXPTEST_EMPTY", ""},           {"UDA_EXPTEST_N1_x2", "/n/one"},
};
static const char* const expand_test_unset = "UDA_EXPTEST_UNSET";

// Shapes with a sensible result in 2.9.3 (and so today): the result is kept
static const ExpandCase unchanged_cases[] = {
    {"download path, variable at the start", "$UDA_EXPTEST_ABS/30420/my_data.nc", "/data/root/30420/my_data.nc"},
    {"variable alone", "$UDA_EXPTEST_ABS", "/data/root"},
    {"variable then a slash", "$UDA_EXPTEST_ABS/", "/data/root/"},
    {"value ends with a slash", "$UDA_EXPTEST_SLASH/x.nc", "/data/root//x.nc"},
    {"relative value is made absolute", "$UDA_EXPTEST_REL/x", "/relative/dir/x"},
    {"empty value", "$UDA_EXPTEST_EMPTY/x", "//x"},
    {"digits and underscores in the name", "$UDA_EXPTEST_N1_x2/f.nc", "/n/one/f.nc"},
    {"no variable", "/plain/path/file.nc", "/plain/path/file.nc"},
    {"empty path", "", ""},
    {"variable in the middle, absolute value", "/mnt/$UDA_EXPTEST_ABS/x.nc", "/mnt/data/root/x.nc"},
    {"variable in the middle, followed by a slash only", "/mnt/$UDA_EXPTEST_ABS/", "/mnt/data/root/"},
};

#endif
