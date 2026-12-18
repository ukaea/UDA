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
//   UDA_EXPTEST_ABS2    = /other             a second absolute value
//   UDA_EXPTEST_BRACE   = /brace             named in the ${NAME} form, which is not a form of variable
//   Q                   = /data/root         a short name, for inputs that grow when expanded
//   UDA_EXPTEST_UNSET                        not in the environment

struct ExpandCase {
    const char* label;
    const char* input;
    const char* expected;
};

static const char* const expand_test_environment[][2] = {
    {"UDA_EXPTEST_ABS", "/data/root"},   {"UDA_EXPTEST_SLASH", "/data/root/"}, {"UDA_EXPTEST_REL", "relative/dir"},
    {"UDA_EXPTEST_EMPTY", ""},           {"UDA_EXPTEST_N1_x2", "/n/one"},   {"UDA_EXPTEST_ABS2", "/other"},
    {"UDA_EXPTEST_BRACE", "/brace"},     {"Q", "/data/root"},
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

// Shapes that were wrong or crashed in 2.9.3 (see the comment on each): the result now
static const ExpandCase corrected_cases[] = {
    // 2.9.3 kept the name: /mnt/UDA_EXPTEST_RELrelative/dir/x
    {"relative value in the middle", "/mnt/$UDA_EXPTEST_REL/x", "/mnt/relative/dir/x"},
    // 2.9.3 kept the name: /mnt/UDA_EXPTEST_EMPTY/x
    {"empty value in the middle", "/mnt/$UDA_EXPTEST_EMPTY/x", "/mnt//x"},
    // 2.9.3 dropped the '$' and kept the name: UDA_EXPTEST_UNSET/x, a path relative to the server's directory
    {"unset variable at the start", "$UDA_EXPTEST_UNSET/x", "$UDA_EXPTEST_UNSET/x"},
    {"unset variable alone", "$UDA_EXPTEST_UNSET", "$UDA_EXPTEST_UNSET"},
    // 2.9.3: /mnt/UDA_EXPTEST_UNSET/x
    {"unset variable in the middle", "/mnt/$UDA_EXPTEST_UNSET/x", "/mnt/$UDA_EXPTEST_UNSET/x"},
    // 2.9.3 crashed when nothing followed the name (a null pointer used as a string)
    {"variable at the end of a longer path", "/mnt/$UDA_EXPTEST_ABS", "/mnt/data/root"},
    {"unset variable at the end of a longer path", "/mnt/$UDA_EXPTEST_UNSET", "/mnt/$UDA_EXPTEST_UNSET"},
    {"dollar at the end of a longer path", "/mnt/$", "/mnt/$"},
    // 2.9.3: an empty result
    {"dollar alone", "$", "$"},
    // 2.9.3 dropped the '$': /x and /mnt//x
    {"dollar before a slash", "$/x", "$/x"},
    {"dollar before a slash in the middle", "/mnt/$/x", "/mnt/$/x"},
    // 2.9.3 expanded the first variable only
    {"two variables at the start", "$UDA_EXPTEST_ABS/$UDA_EXPTEST_ABS2/x", "/data/root/other/x"},
    {"two variables in the middle", "/mnt/$UDA_EXPTEST_ABS/$UDA_EXPTEST_ABS2/x", "/mnt/data/root/other/x"},
    {"a variable then an unset one", "/mnt/$UDA_EXPTEST_ABS/$UDA_EXPTEST_UNSET/x", "/mnt/data/root/$UDA_EXPTEST_UNSET/x"},
    // 2.9.3 dropped the '$' and the braces were not understood: {UDA_EXPTEST_BRACE}/x
    {"braces are not a form of variable", "${UDA_EXPTEST_BRACE}/x", "${UDA_EXPTEST_BRACE}/x"},
    // The name runs to the next slash, as in 2.9.3, so these name no variable (2.9.3 dropped the '$')
    {"name followed by an extension", "$UDA_EXPTEST_ABS.nc", "$UDA_EXPTEST_ABS.nc"},
    {"two names with no slash between", "$UDA_EXPTEST_ABS$UDA_EXPTEST_ABS2/x", "$UDA_EXPTEST_ABS$UDA_EXPTEST_ABS2/x"},
    // 2.9.3: /mntdata/root/x and /mnt/xdata/root/y (the value was stuck onto the text before it)
    {"variable follows text without a slash", "/mnt$UDA_EXPTEST_ABS/x", "/mnt/data/root/x"},
    {"variable follows a name", "/mnt/x$UDA_EXPTEST_ABS/y", "/mnt/x/data/root/y"},
    {"two dollars", "$$UDA_EXPTEST_ABS/x", "$$UDA_EXPTEST_ABS/x"},
};

#endif
