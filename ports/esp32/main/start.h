#include "vm.h"

void start_from_flash(void);          /* once, before anything that is saved is used */
const char *crash_report(void);       /* about the last run, or NULL */
void crash_watch(const VM *vm);       /* whose methods to name in a report */

const char *radio_storage(void);      /* for what the radio keeps: NULL, or what is wrong */
void radio_share(bool with_bluetooth);
