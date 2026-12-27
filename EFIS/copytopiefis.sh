#!/bin/bash
# VERSION 1.0.8
# rsync -t keeps the file times, so only files that changed are written on the Pi (David, 2026-12-05:
# without it every deploy rewrote about 13 MB on the Pi's SD card, Pixi and the fonts included)

# Script to be run from the EFIS directory

# remote directories on the pi-efis computer
piefis_main_dir=/home/david/EFIS/
piefis_support_dir=/home/david/EFIS/support
piefis_linux_dir=/home/david/EFIS/linux/

destination_server=pi-efis.local
user=david

# list of files in the support directory to be copied
# Note: The original list of files is below for reference but this is not used
supportfilelist="supportfilelist.txt"

# Copy one file. A copy that fails stops the script: the Pi then has old and new files mixed
copy() {
    if ! rsync -t "$1" "$2"; then
        echo "NOT COMPLETE: could not copy $1. The Pi has a mix of old and new files: run this again before restarting piefis" >&2
        exit 1
    fi
}

echo 'Copying main files to the Pi Efis'

echo "$destination_server"

copy index.html "$user"@"$destination_server":"$piefis_main_dir"index.html
copy aio_server.py "$user"@"$destination_server":"$piefis_main_dir"aio_server.py
copy flightplan.py "$user"@"$destination_server":"$piefis_main_dir"flightplan.py
copy module_status.py "$user"@"$destination_server":"$piefis_main_dir"module_status.py
copy display_orientation.py "$user"@"$destination_server":"$piefis_main_dir"display_orientation.py
copy qnh_state.py "$user"@"$destination_server":"$piefis_main_dir"qnh_state.py
copy engine_data.py "$user"@"$destination_server":"$piefis_main_dir"engine_data.py
copy engine_times.py "$user"@"$destination_server":"$piefis_main_dir"engine_times.py
copy alarm_ack.py "$user"@"$destination_server":"$piefis_main_dir"alarm_ack.py
copy nav_can.py "$user"@"$destination_server":"$piefis_main_dir"nav_can.py
copy live_values.py "$user"@"$destination_server":"$piefis_main_dir"live_values.py
copy speeds_can.py "$user"@"$destination_server":"$piefis_main_dir"speeds_can.py
copy settings_share.py "$user"@"$destination_server":"$piefis_main_dir"settings_share.py
copy efis_heartbeat.py "$user"@"$destination_server":"$piefis_main_dir"efis_heartbeat.py
copy aircraft_settings.py "$user"@"$destination_server":"$piefis_main_dir"aircraft_settings.py
# engine_times.json (the engine hours) is never copied either
# aircraft_settings.json (the airspeed limits) is never copied: it is kept on the Pi
copy display_settings.py "$user"@"$destination_server":"$piefis_main_dir"display_settings.py
# display_settings.json (the Menu settings) is never copied either

# Read the support files line by line
while IFS= read -r line || [[ -n "$line" ]]; do
    # Trim leading and trailing whitespace
    line=$(echo "$line" | xargs)

    # Skip empty lines and lines starting with '#'
    if [[ -z "$line" || "$line" == \#* ]]; then
        continue
    fi

    echo "copying $line"

    copy support/"$line" "$user"@"$destination_server":"$piefis_support_dir/$line"

done < "./$supportfilelist"

# rsync support/efis-display.js "$user"@"$destination_server":"$piefis_support_dir"efis-display.js
# rsync support/ribbon.mjs "$user"@"$destination_server":"$piefis_support_dir"ribbon.mjs
# # rsync support/airspeedRibbon.mjs "$user"@"$destination_server":"$piefis_support_dir"airspeedRibbon.mjs
# # rsync support/vsi-indicator.mjs "$user"@"$destination_server":"$piefis_support_dir"vsi-indicator.mjs
# rsync support/attitude-indicator.mjs "$user"@"$destination_server":"$piefis_support_dir"attitude-indicator.mjs
# # rsync support/slipBall.mjs "$user"@"$destination_server":"$piefis_support_dir"slipBall.mjs
# rsync support/headingIndicator.mjs "$user"@"$destination_server":"$piefis_support_dir"headingIndicator.mjs
# # rsync support/interaction.mjs "$user"@"$destination_server":"$piefis_support_dir"interaction.mjs
# # rsync support/specialRectangle.mjs "$user"@"$destination_server":"$piefis_support_dir"specialRectangle.mjs
# # rsync support/qnhdisplay.mjs "$user"@"$destination_server":"$piefis_support_dir"qnhdisplay.mjs
# # rsync support/speedDisplay.mjs "$user"@"$destination_server":"$piefis_support_dir"speedDisplay.mjs
# # rsync support/altitudeDisplay.mjs "$user"@"$destination_server":"$piefis_support_dir"altitudeDisplay.mjs
# rsync support/userInput.mjs "$user"@"$destination_server":"$piefis_support_dir"userInput.mjs
# # rsync support/numericWheelDisplay.mjs "$user"@"$destination_server":"$piefis_support_dir"numericWheelDisplay.mjs
# # rsync support/utilityFunctions.mjs "$user"@"$destination_server":"$piefis_support_dir"utilityFunctions.mjs
# # rsync support/tempTimeDisplay.mjs "$user"@"$destination_server":"$piefis_support_dir"tempTimeDisplay.mjs
# # rsync support/airSpeedWheel.mjs "$user"@"$destination_server":"$piefis_support_dir"airSpeedWheel.mjs
# # rsync support/altitudeWheel.mjs "$user"@"$destination_server":"$piefis_support_dir"altitudeWheel.mjs
# # rsync support/brightness.mjs "$user"@"$destination_server":"$piefis_support_dir"brightness.mjs
# # rsync support/temperatureGraph.mjs "$user"@"$destination_server":"$piefis_support_dir"temperatureGraph.mjs
# rsync support/softButtons.mjs "$user"@"$destination_server":"$piefis_support_dir"softButtons.mjs
# rsync support/softButtons.mjs "$user"@"$destination_server":"$piefis_support_dir"softButtons.mjs

#rsync support/pixi.min-v8.1.5.mjs "$user"@"$destination_server":"$piefis_support_dir"pixi.min.mjs
#rsync support/pixi.min-v8.1.5.mjs.map "$user"@"$destination_server":"$piefis_support_dir"pixi.min.mjs.map
#rsync support/pixi-v8.1.5.js "$user"@"$destination_server":"$piefis_support_dir"pixi.js
#rsync support/pixi-v8.1.5.js.map "$user"@"$destination_server":"$piefis_support_dir"pixi.js.map

copy support/pixi-v8.6.6.mjs "$user@$destination_server:$piefis_support_dir/pixi.mjs"
copy support/pixi-v8.6.6.min.mjs "$user@$destination_server:$piefis_support_dir/pixi.min.mjs"
copy support/pixi-v8.6.6.mjs.map "$user@$destination_server:$piefis_support_dir/pixi.mjs.map"
copy support/pixi-v8.6.6.min.mjs.map "$user@$destination_server:$piefis_support_dir/pixi.min.mjs.map"

copy "support/Tahoma Bold.ttf" "$user@$destination_server:$piefis_support_dir/Tahoma\ Bold.ttf"
copy support/Tahoma.ttf "$user@$destination_server:$piefis_support_dir/Tahoma.ttf"
# rsync support/efis-test.js "$user"@"$destination_server":"$piefis_support_dir"efis-test.js



#rsync ../linux/.bash_profile "$user"@"$destination_server":"$piefis_linux_dir".bash_profile
#rsync ../linux/.xinitrc "$user"@"$destination_server":"$piefis_linux_dir".xinitrc
#rsync ../linux/interface-can "$user"@"$destination_server":"$piefis_linux_dir"interface-can
#rsync ../linux/piefis.service "$user"@"$destination_server":"$piefis_linux_dir"piefis.service

echo 'Done'