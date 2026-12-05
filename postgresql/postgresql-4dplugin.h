// 4D command adapter for the PGSQL_* compatibility interface.
#ifndef POSTGRESQL_4DPLUGIN_H
#define POSTGRESQL_4DPLUGIN_H

#include <cstddef>

#include "4DPluginAPI.h"

namespace pgsql_plugin {

// How a command reports its result, used to produce a safe value when an
// exception is caught at the plug-in boundary.
enum class ReturnKind { None, ErrorCode, Handle, Text };

struct CommandEntry {
    const char* name;  // must equal the manifest.json command name, in order
    void (*handler)(PA_PluginParameters);
    ReturnKind returns;
};

// The selector passed to PluginMain is the 1-based index into this table,
// which must stay in the same order as manifest.json (checked by tests).
extern const CommandEntry kCommands[];
extern const size_t kCommandCount;

}  // namespace pgsql_plugin

#endif
