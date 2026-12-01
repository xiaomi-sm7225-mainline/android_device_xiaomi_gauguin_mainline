#!/vendor/bin/sh
# Hand the zones the thermal HAL monitors to the user_space governor: the HAL
# then programs their trip point and gets a uevent when it is crossed, instead
# of polling every 2 s. These zones have no cooling maps, so no kernel
# throttling is lost. Then start the HAL (android.hardware.thermal-service.pixel).
for z in /sys/class/thermal/thermal_zone*; do
    case "$(cat "$z/type")" in
    quiet-thermal)
        echo user_space > "$z/policy" ;;
    esac
done
setprop vendor.thermal.link_ready 1
