#ifndef UDA_PLUGIN_TESTPLUGIN_TESTPLUGIN_AUTHZ_H
#define UDA_PLUGIN_TESTPLUGIN_TESTPLUGIN_AUTHZ_H

#include <plugins/udaPlugin.h>

// Ask the AuthZEN policy decision point named by UDA_TESTPLUGIN_AUTHZ_URL whether the token bearer is authorised.
// Returns "authorised" or "unauthorised..." as a string data block. Built only with OIDC support.
int testplugin_authorise(IDAM_PLUGIN_INTERFACE* plugin_interface);

#endif // UDA_PLUGIN_TESTPLUGIN_TESTPLUGIN_AUTHZ_H
