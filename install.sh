cd dwl
doas make install clean
cd ..

mkdir ~/.config/dwl
cp ./dwl/config.def.cfg ~/.config/dwl/dwl.cfg
cp ./fish/ ./rofi/ ./zathura/ ./foot/ ./mako/ ~/.config/ -r --verbose
cp ./tmux.conf ~/.tmux.conf
cp ./.dwlrc ~/.dwlrc
