/*
 * Driver for local Linux power sources via UPower
 *
 * This driver is not a traditional UPS driver. Instead of communicating
 * with a device via serial or USB, it executes the `upower` command-line
 * tool to read the status of the host system's own batteries.
 *
 * This allows NUT to monitor the battery status of laptops, single-board
 * computers, or any other Linux system with a battery managed by UPower,
 * presenting it as a "virtual UPS".
*/

#include "config.h"
#include "main.h"
#include "attribute.h"
#include "upsconf.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define DRIVER_NAME "linux-upower"
#define DRIVER_VERSION "0.1"

/* driver description structure */
upsdrv_info_t upsdrv_info = {
    DRIVER_NAME,
    DRIVER_VERSION,
    "Gemini (initial implementation)",
    DRV_EXPERIMENTAL,
    { NULL }
};

/* Device path from ups.conf */
static char *device_path = NULL;

/* Forward declarations */
static void parse_upower_output(FILE *pipe);

void upsdrv_initinfo(void)
{
    /* Check if upower command exists */
    if (system("command -v upower >/dev/null 2>&1") != 0) {
        fatalx(EXIT_FAILURE, "The 'upower' command is not available in the system's PATH. This driver cannot function without it.");
    }

    dstate_setinfo("ups.mfr", "Linux");
    dstate_setinfo("ups.model", "UPower Battery");
    dstate_setinfo("device.type", "ups");
}

void upsdrv_updateinfo(void)
{
    FILE *pipe;
    char command[256];

    if (!device_path) {
        upslogx(LOG_ERR, "No UPower device path specified in ups.conf (port = ...)");
        dstate_datastale();
        return;
    }

    snprintf(command, sizeof(command), "upower -i %s", device_path);

    pipe = popen(command, "r");
    if (!pipe) {
        upslog_with_errno(LOG_ERR, "Could not execute '%s'", command);
        dstate_datastale();
        return;
    }

    parse_upower_output(pipe);

    pclose(pipe);
}

void upsdrv_shutdown(void)
{
    /*
     * This is a virtual driver. The shutdown of the host system should be
     * handled by upsmon, configured to react to the state of this "UPS".
     * Therefore, this function is intentionally a no-op.
     */
    upslogx(LOG_NOTICE, "Shutdown command received, but no action will be taken by the driver itself.");
}

void upsdrv_initups(void)
{
    /* Get the device path from ups.conf */
    if ((device_path = getval("port"))) {
        upsdebugx(1, "Using UPower device path: %s", device_path);
    } else {
        fatalx(EXIT_FAILURE, "Required 'port' directive is missing in ups.conf. Please specify the UPower device path (e.g., /org/freedesktop/UPower/devices/battery_BAT0).");
    }
}

void upsdrv_cleanup(void)
{
    /* No-op */
}

static void parse_upower_output(FILE *pipe)
{
    char line[256];
    char key[64];
    char value[192];

    status_init();

    while (fgets(line, sizeof(line), pipe)) {
        /* Simple parsing: find first ':', split key/value */
        char *colon = strchr(line, ':');
        if (colon) {
            size_t key_len = colon - line;
            strncpy(key, line, key_len);
            key[key_len] = '\0';

            /* Trim leading whitespace from value */
            char *val_start = colon + 1;
            while (*val_start == ' ' || *val_start == '\t') {
                val_start++;
            }
            /* Trim trailing newline */
            char *val_end = strchr(val_start, '\n');
            if (val_end) {
                *val_end = '\0';
            }
            strncpy(value, val_start, sizeof(value) - 1);
            value[sizeof(value) - 1] = '\0';

            /* Map keys to NUT variables */
            if (strcmp(key, "  state") == 0) {
                if (strstr(value, "discharging")) {
                    status_set("OB");
                    status_set("DISCHRG");
                } else if (strstr(value, "charging")) {
                    status_set("OL");
                    status_set("CHRG");
                } else if (strstr(value, "fully-charged")) {
                    status_set("OL");
                }
            } else if (strcmp(key, "  percentage") == 0) {
                dstate_setinfo("battery.charge", value);
            } else if (strcmp(key, "  voltage") == 0) {
                dstate_setinfo("battery.voltage", value);
            } else if (strcmp(key, "  energy-rate") == 0) {
                dstate_setinfo("ups.load", value); /* Represent as load */
            } else if (strcmp(key, "  time to empty") == 0) {
                /* upower gives "X,Y hours", need to convert to seconds */
                /* For now, just store the string */
                dstate_setinfo("battery.runtime", value);
            }
        }
    }

    status_commit();
    dstate_dataok();
}