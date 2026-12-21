// DrumMachineClap.h
// The three entry functions clap-wrapper links into every format.

#pragma once

bool tbdm_entry_init (const char* pluginPath);
void tbdm_entry_deinit();
const void* tbdm_entry_get_factory (const char* factoryId);
