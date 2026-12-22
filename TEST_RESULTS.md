# Test results

Written by `python tools/test.py`; do not edit by hand. Every line is an observation made on a running virtual machine; in `usb_model` the USB driver runs against a model of the hardware instead.

- Date: 2026-12-22 23:31
- Result: **806 of 806 checks passed**, 50 groups, 168 s
- Accelerator: whpx (groups ending in `_tcg` use full emulation)

## kernel_hw (6.7 s)

- pass kernel self-test
- pass selftest: format   ok
- pass selftest: pmm      ok
- pass selftest: heap     ok
- pass selftest: vmm      ok
- pass selftest: vmspace  ok
- pass selftest: threads  ok
- pass selftest: mouse    ok
- pass selftest: tmpfs    ok
- pass selftest: rootfs   ok
- pass user-space test program (2148 checks)

## kernel_tcg (11.4 s)

- pass kernel self-test
- pass selftest: format   ok
- pass selftest: pmm      ok
- pass selftest: heap     ok
- pass selftest: vmm      ok
- pass selftest: vmspace  ok
- pass selftest: threads  ok
- pass selftest: mouse    ok
- pass selftest: tmpfs    ok
- pass selftest: rootfs   ok
- pass user-space test program (2148 checks)

## shell (5.6 s)

- pass echo and variables of the environment
- pass pipes
- pass redirection
- pass && and ||
- pass globbing
- pass sort
- pass unicode survives
- pass recursive copy
- pass recursive delete
- pass copy into itself refused
- pass unknown command reports an error
- pass background process
- pass kill ends a spinning process
- pass Ctrl+C stops the foreground program
- pass devices found
- pass real-time clock (Tue 2026-12-22 22:28:34 UTC+0)
- pass no memory lost over 30 processes

## fuzz_hw_1 (16.4 s)

- pass system call fuzzing, seed 1 (39363 calls)
- pass system call fuzzing, seed 2 (34347 calls)
- pass system call fuzzing, seed 3 (41168 calls)
- pass system call fuzzing, seed 4 (40712 calls)
- pass system still works afterwards
- pass test program passes after fuzzing

## fuzz_hw_2 (14.7 s)

- pass system call fuzzing, seed 5 (42536 calls)
- pass system call fuzzing, seed 6 (39626 calls)
- pass system call fuzzing, seed 7 (39022 calls)
- pass system call fuzzing, seed 8 (41604 calls)
- pass system still works afterwards
- pass test program passes after fuzzing

## fuzz_tcg (34.2 s)

- pass system call fuzzing, seed 11 (41989 calls)
- pass system call fuzzing, seed 12 (42437 calls)
- pass system call fuzzing, seed 13 (42655 calls)
- pass system call fuzzing, seed 14 (39133 calls)
- pass system still works afterwards
- pass test program passes after fuzzing

## small_memory (3.4 s)

- pass desktop and editor run with 160 MB

## panic (4.0 s)

- pass panic report with a backtrace
- pass panic screen is visible

## persistence (5.3 s)

- pass reboot command restarts the machine
- pass small file after the reboot
- pass large file after the reboot
- pass its last line
- pass shutdown command powers the machine off
- pass after shutdown: volume consistent
- pass volume marked clean
- pass host reads the same data
- pass deleted file is gone

## crash_1 (20.3 s)

- pass power loss 1.1 after sync 131: volume consistent
- pass power loss 1.1: synced data survived
- pass power loss 1.2 after sync 416: volume consistent
- pass power loss 1.2: synced data survived
- pass power loss 1.3 after sync 393: volume consistent
- pass power loss 1.3: synced data survived
- pass system starts again after 3 power losses
- pass after recovery: volume consistent

## crash_2 (21.0 s)

- pass power loss 2.1 after sync 470: volume consistent
- pass power loss 2.1: synced data survived
- pass power loss 2.2 after sync 456: volume consistent
- pass power loss 2.2: synced data survived
- pass power loss 2.3 after sync 93: volume consistent
- pass power loss 2.3: synced data survived
- pass system starts again after 3 power losses
- pass after recovery: volume consistent

## net_hw (5.3 s)

- pass address by DHCP
- pass ping the gateway
- pass HTTP download
- pass redirect
- pass chunked transfer
- pass 3 MB download
- pass missing page reports 404
- pass connection refused is reported
- pass guest web server returns the 3 MB unchanged
- pass six connections at the same time

## net_tcg (6.7 s)

- pass address by DHCP
- pass ping the gateway
- pass HTTP download
- pass redirect
- pass chunked transfer
- pass 3 MB download
- pass missing page reports 404
- pass connection refused is reported
- pass guest web server returns the 3 MB unchanged
- pass six connections at the same time

## windows (23.5 s)

- pass Super opens the applications
- pass search and start with the keyboard
- pass typing reaches the active window
- pass move by the title bar
- pass quick drags lose nothing
- pass a moving glass window is redrawn at least 40 times a second
- pass a desktop at rest draws only the hand of the clock and the blinking cursor
- pass resize by the rounded corner
- pass resize by the left edge
- pass resize by the top edge
- pass a window keeps its smallest size
- pass Window menu: Centre
- pass Zoom fills the space between menu bar and Dock
- pass double click on the title bar restores the size
- pass dragged to the top it is zoomed
- pass dragged to the left edge it takes the left half
- pass and is marked as tiled
- pass dragged away it has its old size again
- pass Super+Right takes the right half
- pass a new window is active
- pass Window menu: Tile Left
- pass a click activates a window behind
- pass Alt+Tab shows the switcher
- pass and changes the window when Alt is released
- pass and back
- pass yellow button: into the Dock
- pass a click in the Dock brings it back
- pass green button: full size
- pass and back
- pass Super+D shows the desktop
- pass and the windows again
- pass Super+H hides the program
- pass its Dock icon shows it again
- pass Alt and drag moves a window from anywhere
- pass red button closes
- pass its process has ended
- pass Alt+F4 closes
- pass no window is left

## menu_bar (29.8 s)

- pass menu bar without a window
- pass menu bar of Terminal
- pass menu bar of Finder
- pass menu bar of Text Editor
- pass menu bar of Web Viewer
- pass menu bar of Calculator
- pass menu bar of System Monitor
- pass menu bar of System Settings
- pass menu bar of Paint
- pass menu bar of Player
- pass menu bar of Snake
- pass menu bar of About NovaOS
- pass it follows the active window
- pass Terminal: Quit in its menu
- pass Finder: Quit in its menu
- pass Text Editor: Quit in its menu
- pass Web Viewer: Quit in its menu
- pass Calculator: Quit in its menu
- pass System Monitor: Quit in its menu
- pass System Settings: Quit in its menu
- pass Paint: Quit in its menu
- pass Player: Quit in its menu
- pass Snake: Quit in its menu
- pass About NovaOS: Quit in its menu
- pass all programs have ended
- pass the menu bar is the one of the desktop again

## menus (30.8 s)

- pass a click opens a menu
- pass the pointer moves on to the next menu
- pass Esc closes it
- pass a second click closes it
- pass a click elsewhere closes it
- pass System Information shows the system in the Terminal
- pass Clear empties the Terminal
- pass Bigger Text
- pass Default Size
- pass press, drag and release chooses an entry
- pass F10 opens the first menu
- pass arrow keys change the menu
- pass Enter chooses
- pass Quit closes all windows of the program
- pass a grey entry does nothing
- pass as List
- pass submenu: sorted by size
- pass the choice is kept
- pass About This NovaOS
- pass System Settings…
- pass Force Quit… opens the System Monitor
- pass Applications…
- pass Restart… asks first
- pass and can be cancelled
- pass Shut Down… asks first
- pass and can be cancelled
- pass About Finder
- pass Help: NovaOS Help
- pass Help: Keyboard Shortcuts
- pass Help: Terminal Commands
- pass Go menu of the desktop
- pass context menu of the desktop: New Folder with a name
- pass its icon is there
- pass Rename
- pass double click opens it
- pass Move to Trash
- pass widgets can be hidden
- pass and shown

## dock (29.1 s)

- pass icons in the Dock
- pass it is in the middle
- pass and floats above the lower edge
- pass the name appears above the icon
- pass icons grow under the pointer
- pass Finder starts from the Dock
- pass Terminal starts from the Dock
- pass Text Editor starts from the Dock
- pass Web Viewer starts from the Dock
- pass Paint starts from the Dock
- pass Calculator starts from the Dock
- pass System Monitor starts from the Dock
- pass System Settings starts from the Dock
- pass a dot marks the running programs
- pass the icon of a running program activates its window
- pass a second click minimises it
- pass its picture in the Dock restores it
- pass context menu of a program
- pass taken out of the Dock it is gone after it ends
- pass and stays out
- pass a running program without a fixed place shows up
- pass and stays when asked to
- pass icons can be moved
- pass Trash opens
- pass Super+Q ends one program after the other
- pass a file dropped on a program is opened by it
- pass a file dropped on the Trash is moved there
- pass Empty Trash… empties it after a question
- pass Applications opens the overview
- pass a category shows its programs
- pass the search finds files too
- pass and opens them
- pass a click elsewhere closes the overview

## monkey_1 (34.8 s)

- pass 263 random actions with files, terminal, editor: no program has crashed
- pass the desktop was started only once
- pass and still opens windows

## monkey_2 (34.7 s)

- pass 273 random actions with settings, monitor, calculator: no program has crashed
- pass the desktop was started only once
- pass and still opens windows

## monkey_3 (34.2 s)

- pass 252 random actions with paint, browser, player, snake: no program has crashed
- pass the desktop was started only once
- pass and still opens windows

## panels (25.7 s)

- pass volume symbol: shows the sound device
- pass a click on the slider sets the volume
- pass and it can be dragged
- pass a second click closes the panel
- pass network symbol: the real addresses
- pass power symbol: says that there is no battery
- pass Control Center
- pass Dark Mode switches the appearance
- pass and back
- pass Night Light takes blue out of the picture
- pass the brightness slider makes the screen darker
- pass and brighter again
- pass Do Not Disturb keeps notifications away
- pass a notification appears
- pass the pictures are in the folder
- pass a click dismisses it
- pass a text that is too long is cut off
- pass the clock opens the calendar with the current month
- pass and the last notifications
- pass a new one is added to the open list and covers nothing
- pass beside another open panel there is room for it
- pass opening the list takes the notification away
- pass next month
- pass volume keys
- pass show the volume
- pass mute key
- pass the volume is kept for the next start
- pass Ctrl+Space and typing finds a program
- pass Enter starts it
- pass widgets show processor, memory, disk and running time
- pass the memory shown is the real one

## battery (8.6 s)

- pass the menu bar shows a battery
- pass its panel says what is known
- pass fastfetch too
- pass a battery that is described as missing is not shown

## finder_look (20.8 s)

- pass sidebar: Applications
- pass sidebar: Desktop
- pass sidebar: Documents
- pass sidebar: Downloads
- pass sidebar: Pictures
- pass sidebar: Music
- pass sidebar: Home
- pass sidebar: NovaOS
- pass sidebar: Trash
- pass sidebar: Recents
- pass back button
- pass forward button
- pass Recents shows new files
- pass Go to Folder…
- pass all files are shown, the hidden one is not
- pass hidden files on demand
- pass a click selects
- pass Space: Quick Look shows the text
- pass arrow key: the next file
- pass Esc closes it
- pass list view
- pass a click on a column sorts, a second one reverses
- pass typing selects by name
- pass Get Info
- pass double click opens a folder
- pass an empty folder says so
- pass Backspace goes up
- pass the path at the bottom can be clicked
- pass search finds files in folders below
- pass Esc ends the search
- pass a long folder scrolls
- pass programs start from Applications

## finder_files (24.2 s)

- pass New Folder
- pass New Text File
- pass Rename keeps the ending
- pass a name that is taken is refused with a message
- pass and nothing is lost
- pass a folder is not copied into itself
- pass copy and paste makes a second file
- pass Undo removes the copy
- pass Duplicate
- pass cut and paste moves
- pass Undo brings it back
- pass drag into a folder moves
- pass with Ctrl it copies
- pass the copy is complete
- pass drag to the sidebar
- pass Delete moves to the Trash
- pass Undo Move to Trash
- pass Put Back
- pass Ctrl adds to the selection
- pass several items at once
- pass Delete Immediately asks, then deletes
- pass Empty Trash
- pass files made elsewhere appear by themselves
- pass Open Terminal Here
- pass Open With
- pass drag from one window to another

## terminal (22.3 s)

- pass help lists the commands in groups
- pass pwd
- pass mkdir, cd
- pass the prompt shows the folder
- pass touch, ls
- pass echo and cat
- pass whoami
- pass uname
- pass uptime
- pass fastfetch shows logo and values
- pass fastfetch: version as reported by the kernel
- pass fastfetch: memory of this machine (700 MB)
- pass fastfetch: resolution
- pass fastfetch: address
- pass fastfetch: in colour
- pass fastfetch: the processor System Monitor shows
- pass arrow up: the last command
- pass Tab completes names
- pass Ctrl+C stops a program
- pass long output scrolls
- pass the wheel shows earlier lines
- pass typing jumps back to the end
- pass double click selects a word, copy
- pass drag selects
- pass paste
- pass find scrolls to the text
- pass a second tab
- pass a click changes the tab, which is still where it was
- pass exit closes the tab
- pass light window on request
- pass the window closes with the last shell
- pass every program is explained by help
- pass and every command listed exists
- pass help NAME explains one

## editor (20.1 s)

- pass unsaved changes are marked
- pass typing, undo, redo and save
- pass select all, copy and paste
- pass Undo takes the paste back
- pass double click selects a word, typing replaces it
- pass find counts the places
- pass replace all
- pass go to a line
- pass a saved document closes at once
- pass closing with changes asks
- pass Cancel keeps the window
- pass Don't Save closes
- pass and changes nothing
- pass the save dialog: another folder, a name
- pass the window has the name
- pass an existing file is not replaced without a question
- pass and then it is
- pass Revert
- pass Open… with a double click
- pass program text is coloured, and it can be turned off
- pass a file of 3000 lines
- pass scrolls with the wheel

## old_faults (11.4 s)

- pass a notification dismissed right after the start is gone at once
- pass the first click after a closed menu counts
- pass and after a context menu
- pass the volume is shown although a panel is still closing
- pass a press does not stop a window halfway to its new size
- pass a menu command shows its final picture at once

## calculator (12.1 s)

- pass 7 × 8 − 6 with the mouse
- pass goes on with the result
- pass AC
- pass 2*(3+4)^2 = 98
- pass 1/8 = 0.125
- pass sqrt(2)*sqrt(2) = 2
- pass 5!-20% = 119.8
- pass 0.1+0.2 = 0.3
- pass sin(pi/2) = 1
- pass 1/0 is refused
- pass scientific keys
- pass degrees
- pass history
- pass an old result can be used again
- pass paste
- pass the layout is remembered

## paint_shapes (26.0 s)

- pass Line
- pass with Shift it is straight
- pass Oval
- pass filled and with Shift a circle
- pass Text, with letters that are shortcuts of tools
- pass Escape leaves the picture as it was
- pass Undo removes the text only
- pass Size…, cropped
- pass the rest stays in place
- pass Size…, scaled
- pass the drawing is half as big
- pass Mirror Vertically
- pass Escape keeps the size
- pass a picture dropped on the window opens

## paint (27.0 s)

- pass a new picture is white
- pass the brush draws
- pass Undo
- pass Redo
- pass Fill with a colour of the palette
- pass the eraser
- pass a filled rectangle
- pass Pick a Colour takes it from the picture
- pass copy, paste and move a part
- pass Save As…
- pass it is a real bitmap of the right size
- pass Invert Colours
- pass Turn Right
- pass and Undo
- pass Mirror
- pass Crop to Selection
- pass zoom
- pass closing asks
- pass and closes
- pass the saved picture opens unchanged
- pass Set as Wallpaper
- pass and it is there

## snake (19.6 s)

- pass the snake eats and grows (3)
- pass Space pauses
- pass it really stands still
- pass the wall ends the game
- pass the best result is kept
- pass New Game
- pass the fast game runs into the wall sooner

## settings (24.2 s)

- pass light appearance
- pass dark appearance
- pass accent colour
- pass and the controls have it
- pass the volume slider
- pass mute
- pass another wallpaper
- pass a picture of the user
- pass larger Dock
- pass smaller Dock
- pass magnification can be turned off
- pass the icons keep their size then
- pass widgets can be hidden
- pass and shown
- pass German keyboard: y and z change places
- pass English again
- pass fastest pointer
- pass time zone: the clock goes four hours forward
- pass the shell agrees
- pass and the menu bar
- pass storage: the numbers of the file system
- pass network: address and hardware address as reported by ifconfig
- pass another name
- pass the chosen resolution is ticked
- pass another resolution: window, Dock and menu bar fit
- pass closes
- pass the new name is in the prompt

## web_viewer (24.3 s)

- pass start page with favourites
- pass an address opens the page
- pass its text
- pass a click on a link
- pass back
- pass Alt+Right: forward
- pass Reload asks the server again
- pass larger text
- pass add a bookmark
- pass the start page has it, and the last pages
- pass History menu
- pass Bookmarks menu
- pass and it can be removed
- pass a page with a form
- pass its picture is shown
- pass a form is sent
- pass the server gets exactly what was typed
- pass Enter sends it too
- pass a link into the middle of a page
- pass Home key
- pass the wheel
- pass double click and Ctrl+C copy a word
- pass Save Page As…
- pass Show Source opens the Text Editor
- pass the answer of the server to a wrong address
- pass a computer that refuses the connection
- pass encrypted pages: says that they are not supported
- pass files of this computer
- pass Esc stops loading

## monitor (25.0 s)

- pass the overview shows all four graphs
- pass a program that computes without end shows in the load
- pass memory: the numbers of the kernel
- pass processes, the busiest first
- pass End Process asks
- pass Cancel leaves it running
- pass End Process ends it
- pass and it disappears from the list
- pass sorted by name
- pass search
- pass the load has gone down again
- pass devices: as many as lspci lists

## robustness (13.8 s)

- pass the kernel test program passes beside a running desktop
- pass the window of a program that was stopped disappears
- pass a program that does not answer is closed by force
- pass and has ended
- pass a second desktop does not start
- pass after a crash the desktop starts again and the open windows come back
- pass and work as before
- pass Shut Down from the menu switches the computer off

## ps2_mouse (8.9 s)

- pass no tablet in this machine
- pass a click opens the system menu
- pass a double click opens an icon
- pass windows can be moved
- pass the wheel scrolls down
- pass and up

## desktop_tcg (32.6 s)

- pass typing
- pass moving
- pass quick drags lose nothing
- pass Zoom
- pass two quick clicks are a double click even if the desktop gets to the second one much later
- pass two slow ones are none even if it handles them together
- pass closing

## sound (20.2 s)

- pass the Player shows what it plays
- pass time goes on
- pass Space pauses
- pass arrow keys jump
- pass next piece
- pass previous piece
- pass a second Player plays at the same time
- pass Repeat starts again
- pass a file that is no sound
- pass play in the shell
- pass the recording has the first tone alone
- pass the second alone
- pass and both mixed
- pass at volume 0 nothing can be heard

## sound_interface (28.6 s)

- pass a file dropped on the Player is played
- pass silence while nothing happens
- pass the volume keys make a sound
- pass a notification does
- pass not when interface sounds are turned off
- pass without a sound card: the symbol in the menu bar is crossed out
- pass and the Player says so
- pass volume says so too

## usb_model (1.0 s)

- pass scenes
- pass computer: the scene has been played
- pass computer: found: port 9: 1003:0003, full speed, mouse
- pass computer: found: port 10: 1002:0002, low speed, mouse
- pass computer: found: port 11: 1005:0005, high speed, hub with 4 ports
- pass computer: found: port 11.4: 1001:0001, low speed, keyboard
- pass computer: found: port 14: 1004:0004, full speed, no driver
- pass computer: one keyboard and two mice are counted
- pass computer: the lights are set at the start: num lock
- pass computer: each device uses its own reports, not the simple ones
- pass computer: shift and a in one report: shift comes first
- pass computer: more keys and releases
- pass computer: too many keys at once: nothing changes
- pass computer: all keys released
- pass computer: a mouse with numbered reports
- pass computer: a second mouse: the buttons of both count
- pass computer: buttons released
- pass computer: a report without news is no event
- pass computer: a report with an unknown number is left alone
- pass computer: the light of caps lock goes on
- pass computer: and off
- pass computer: caps lock
- pass computer: a short report: nothing is left of the one before
- pass computer: 700 fast movements arrive one by one
- pass computer: keyboard pulled out: its keys are let go
- pass computer: and plugged into another port
- pass computer: it works there
- pass computer: the whole hub pulled out
- pass computer: the button of a mouse is let go too
- pass computer: no memory is lost
- pass computer: nothing is left to work with
- pass computer: hub and keyboard plugged in again
- pass computer: no mistake in the use of the controller
- pass computer: every event came with an interrupt
- pass stubborn: the scene has been played
- pass stubborn: the firmware is told that the controller is taken
- pass stubborn: ports are switched on
- pass stubborn: found: port 2: 2002:0001, low speed, keyboard
- pass stubborn: found: port 3: 2003:0002, full speed, mouse
- pass stubborn: found: port 4: 2004:0001, full speed, keyboard
- pass stubborn: found: port 5: 2005:0002, low speed, mouse
- pass stubborn: found: port 7: 2007:0001, low speed, keyboard
- pass stubborn: found: port 1 does not answer
- pass stubborn: found: port 6 does not answer
- pass stubborn: devices that do not answer hold the others up for less than three seconds
- pass stubborn: simple reports for those that do not describe their own
- pass stubborn: simple keyboard and mouse reports
- pass stubborn: the others
- pass stubborn: no mistake in the use of the controller
- pass stubborn: every event came with an interrupt
- pass hubs: the scene has been played
- pass hubs: found: port 1.3: 1005:0005, full speed, hub
- pass hubs: found: port 1.3.2: 1001:0001, low speed, keyboard
- pass hubs: found: port 1.3.1: 1002:0002, full speed, mouse
- pass hubs: found: port 1.1.7: 3001:0001, high speed, keyboard
- pass hubs: found: port 2.1.1.1.1: 1005:0005, high speed, hub
- pass hubs: found: port 2.1.1.1.1.2: 3003:0002, low speed, mouse
- pass hubs: found: port 2.1.1.1.1.1: 1005:0005, high speed, hub
- pass hubs: a device behind a sixth hub is out of reach
- pass hubs: reports through several hubs
- pass hubs: after an error nothing is lost
- pass hubs: the same after two refusals
- pass hubs: the hub is asked about itself
- pass hubs: one more key
- pass hubs: too many errors: the device is started again
- pass hubs: and its key let go
- pass hubs: after plugging the hubs in again
- pass hubs: a port that the hub has switched off gets its power back
- pass hubs: and its keyboard works again
- pass hubs: no mistake in the use of the controller
- pass hubs: every event came with an interrupt
- pass neighbours: the scene has been played
- pass neighbours: the good ones are found
- pass neighbours: the others are not
- pass neighbours: and they work
- pass neighbours: translators are cleaned after a broken transfer
- pass neighbours: no mistake in the use of the controller
- pass neighbours: every event came with an interrupt
- pass slow: the scene has been played
- pass slow: it is found
- pass slow: and works
- pass slow: no mistake in the use of the controller
- pass slow: every event came with an interrupt
- pass off: the scene has been played
- pass off: the controller has been stopped and reset
- pass off: and stays that way
- pass off: no mistake in the use of the controller
- pass off: every event came with an interrupt
- pass garbage: the scene has been played
- pass garbage: found: usages
- pass garbage: found: ranges
- pass garbage: found: depth
- pass garbage: found: saved
- pass garbage: found: no bits
- pass garbage: found: many reports
- pass garbage: found: long lights
- pass garbage: found: 32 bits
- pass garbage: found: huge
- pass garbage: found: cut off
- pass garbage: found: long item
- pass garbage: found: twelve interfaces
- pass garbage: nothing is lost or left over
- pass garbage: most of them were tried
- pass garbage: the good keyboard still works
- pass garbage: no mistake in the use of the controller
- pass garbage: every event came with an interrupt
- pass remapping: the scene has been played
- pass remapping: all of it is off, the rest as it was
- pass remapping: what is off or missing is left alone
- pass remapping: the log tells
- pass remapping: no mistake in the use of the controller
- pass remapping: every event came with an interrupt
- pass silent: the scene has been played
- pass silent: found
- pass silent: a key
- pass silent: a movement
- pass silent: interrupts
- pass silent: no mistake in the use of the controller
- pass failure: the scene has been played
- pass failure: the key is let go
- pass failure: everything works again
- pass failure: no memory is lost
- pass failure: given up after too many failures
- pass failure: and stopped
- pass failure: no mistake in the use of the controller
- pass failure: every event came with an interrupt
- pass vanished: the scene has been played
- pass vanished: the driver notices and ends
- pass vanished: the key is let go
- pass vanished: no mistake in the use of the controller
- pass vanished: every event came with an interrupt
- pass reports: the scene has been played
- pass reports: found: 4001:0001, full speed, keyboard
- pass reports: found: 4002:0002, full speed, mouse
- pass reports: found: 4003:0003, full speed, no driver
- pass reports: found: 4004:0002, full speed, mouse
- pass reports: found: 4005:0005, full speed, keyboard and mouse
- pass reports: found: 4006:0002, full speed, mouse
- pass reports: found: 4007:0002, full speed, mouse
- pass reports: broken descriptions: the simple reports are used
- pass reports: a keyboard with one bit for each key
- pass reports: its modifiers
- pass reports: louder, while the letter is still held
- pass reports: both released
- pass reports: axes of 12 bits
- pass reports: an absolute position
- pass reports: keyboard and mouse in one receiver, reports longer than a packet
- pass reports: a game pad is no mouse
- pass reports: no mistake in the use of the controller
- pass reports: every event came with an interrupt
- pass bounce: the scene has been played
- pass bounce: a bouncing plug is one device, reset once
- pass bounce: another device in its place
- pass bounce: found in the end
- pass bounce: and it works
- pass bounce: nothing is counted twice
- pass bounce: no memory is lost
- pass bounce: no mistake in the use of the controller
- pass bounce: every event came with an interrupt

## live_image (11.7 s)

- pass volume of a CD
- pass its files
- pass start entry for UEFI
- pass partition table
- pass its copy at the end
- pass partition and start entry are the same volume
- pass it holds the same files
- pass programs are complete
- pass a stick with copies of the files starts
- pass a larger stick that the image was written to starts
- pass an incomplete copy is explained
- pass and a key leads back to the firmware

## live_cd (10.2 s)

- pass it runs from memory and leaves the disks alone
- pass a notification tells what that means
- pass files can be created
- pass a file of 51 MB
- pass it takes space
- pass About names the memory
- pass the question before switching off warns
- pass it switches off
- pass both disks are exactly as before

## live_usb (11.9 s)

- pass typed text arrives
- pass a key that is held repeats
- pass Shift and Caps Lock
- pass a keyboard is unplugged
- pass and plugged in elsewhere
- pass it works at once
- pass stick, hub and tablet are unplugged
- pass the system goes on without the stick
- pass a mouse is plugged in
- pass it tells movements instead of places (speed 100 %)

## live_usb_old (12.6 s)

- pass typed text arrives
- pass a key that is held repeats
- pass Shift and Caps Lock
- pass a keyboard is unplugged
- pass and plugged in elsewhere
- pass it works at once
- pass stick, hub and tablet are unplugged
- pass the system goes on without the stick
- pass a mouse is plugged in
- pass it tells movements instead of places (speed 50 %)

## clocks (9.6 s)

- pass HPET
- pass without HPET: ACPI timer
- pass only the old PIT
- pass full emulation
- pass three seconds are three seconds (HPET)
- pass three seconds are three seconds (ACPI timer)
- pass three seconds are three seconds (PIT)
- pass three seconds are three seconds (HPET)

## computers (10.6 s)

- pass nothing but a CD and a screen
- pass sound: a second controller has the speakers
- pass 6 GB of memory and 4 processors
- pass a remapping unit for devices
- pass a processor without newer features
- pass an interrupt controller in its newer mode
- pass interrupts of USB arrive there too

## other_screens (18.1 s)

- pass red and blue the other way round
- pass a screen whose size cannot be changed

## own_clock (11.3 s)

- pass the notification is shown completely
- pass summer time, the clock is right
- pass another zone: still the time of this computer
- pass switched to UTC: two hours later
- pass and back

## power_button (17.3 s)

- pass without a desktop it switches off
- pass the desktop asks
- pass an installed system asks as well
- pass Cancel
- pass a second press means yes
- pass files are written first
- pass a missing keyboard and mouse are reported
- pass without them there is no question

## messages (26.2 s)

- pass "verbose" shows it from the beginning
- pass no desktop after 20 seconds: the log appears

