#include <stdlib.h>
#include <systemd/sd-bus.h>

int main(int argc, char **argv)
{
    int count = argc == 2 ? atoi(argv[1]) : 1000;
    sd_bus *bus = NULL;
    if (count < 0 || count > 100000 || sd_bus_open_system(&bus) < 0) return 1;
    for (int i = 0; count == 0 || i < count; i++) {
        sd_bus_message *reply = NULL;
        int r = sd_bus_call_method(bus, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
                                   "org.maccontrol.Macfand1", "GetStatus", NULL, &reply, "");
        sd_bus_message_unref(reply);
        if (r < 0) { sd_bus_unref(bus); return 2; }
    }
    sd_bus_unref(bus);
    return 0;
}
