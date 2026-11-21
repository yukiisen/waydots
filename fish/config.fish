set -g fish_greeting ""

# Set up dbus if it's not already running
if not set -q DBUS_SESSION_BUS_ADDRESS
    bass eval (dbus-launch --sh-syntax)
    set -gx DBUS_SESSION_BUS_ADDRESS $DBUS_SESSION_BUS_ADDRESS
    # Set up XDG_RUNTIME_DIR if it's missing
    if not set -q XDG_RUNTIME_DIR
        set -gx XDG_RUNTIME_DIR /run/user/(id -u)
    end
    dbus-run-session dwl
end

export XDG_SESSION_TYPE=wayland

if status is-interactive
    if test $TMUX # could be "set -q TMUX"
        alias fzf="fzf --tmux"
    end

    alias mpvsearch="mpv \$(find -maxdepth 4 | rg \"mp4|webm|mp3\" | kiri --gaps)"
    alias mpvlist="mpv \$(ls | kiri --gaps)"
    alias fastfetch="fastfetch --structure-disabled CPU:GPU:Display:Theme:Icons:Cursor:Font:Locale:TerminalFont"

    fish_vi_key_bindings
end

function multicd
    echo cd (string repeat -n (math (string length -- $argv[1]) - 1) ../)
end
abbr --add dotdot --regex '^\.\.+$' --function multicd

alias msdf-atlas-gen="wine ~/Documents/apps/msdf-atlas-gen.exe"
alias rcli="redis-cli"
alias rtui="redis_tui"

alias ta="tmux a"

alias l="exa --icons --group-directories-first"
alias la="l -a"
alias ll="l -l"
alias lla="l -la"

alias todo="cat ~/Documents/Projects/todo.md"
alias todoi="nvim ~/Documents/Projects/todo.md"

# mobile controls:
# alias voice+="adb shell input keyevent 24 & echo ok"
# alias voice-="adb shell input keyevent 25 & echo ok"
# alias openlark="adb shell input tap 300 1250"
# alias voiceonly="adb shell input tap 50 950 && adb shell input tap 50 950 & echo ok"
# alias videomode="adb shell input tap 300 400 & echo ok"

# alias tap="adb shell input tap"
alias minput="adb shell input"

# alias mplay="adb shell media dispatch play & echo ok"
# alias mpause="adb shell media dispatch pause & echo ok"
# alias mnext="adb shell media dispatch next & echo ok"
# alias mprev="adb shell media dispatch previous & echo ok"

# alias dscroll="adb shell input swipe 300 900 300 300"
# alias uscroll="adb shell input swipe 300 300 300 900"

# zoxide init
zoxide init --cmd cd fish | source 

set --export EDITOR nvim

# current zig version
# set --export PATH ~/Documents/apps/zig/ $PATH
set --export PATH ~/Documents/apps/crystal/bin/ $PATH
set --export PATH ~/Documents/apps/odin/ $PATH
set --export PATH ~/Documents/apps/danser/ $PATH
set --export PATH ~/.local/bin/ $PATH
set --export PATH ~/.zvm/bin/ $PATH

set --export DOTNET_ROOT $HOME/.dotnet
set --export PATH $PATH:$DOTNET_ROOT:$DOTNET_ROOT/tools

# Android Stuff
set --export ANDROID_HOME $HOME/Android
set --export PATH $ANDROID_HOME/cmdline-tools/latest/bin $PATH

set --export JAVA_HOME /usr/lib/jvm/openjdk21
set --export PATH $JAVA_HOME/bin $PATH

# bun
set --export BUN_INSTALL "$HOME/.bun"
set --export PATH $BUN_INSTALL/bin $PATH

# Golang
set --export PATH $HOME/go/bin $PATH

# C libs
set --export PKG_CONFIG_PATH /usr/local/lib/pkgconfig $PKG_CONFIG_PATH
set --export PKG_CONFIG_PATH /usr/lib/pkgconfig $PKG_CONFIG_PATH
set --export PKG_CONFIG_PATH /usr/lib $PKG_CONFIG_PATH

# enable this if xterm is not a known terminal type
# set --export TERM kitty

set --export TERM xterm-256color

# # locales 
# set -x LANG en_US.UTF-8
# set -x LC_ALL en_US.UTF-8

function __complete_syncthing
    set -lx COMP_LINE (commandline -cp)
    test -z (commandline -ct)
    and set COMP_LINE "$COMP_LINE "
    /usr/bin/syncthing
end
complete -f -c syncthing -a "(__complete_syncthing)"


# BEGIN opam configuration
# This is useful if you're using opam as it adds:
#   - the correct directories to the PATH
#   - auto-completion for the opam binary
# This section can be safely removed at any time if needed.
test -r '/home/yuki/.opam/opam-init/init.fish' && source '/home/yuki/.opam/opam-init/init.fish' > /dev/null 2> /dev/null; or true
# END opam configuration
