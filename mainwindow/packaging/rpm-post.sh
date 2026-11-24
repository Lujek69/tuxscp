# Odświeżenie pamięci podręcznej ikon i skojarzeń adresów (sftp://, ftp://, …)
touch --no-create /usr/share/icons/hicolor >/dev/null 2>&1 || :
gtk-update-icon-cache -q /usr/share/icons/hicolor >/dev/null 2>&1 || :
update-desktop-database -q /usr/share/applications >/dev/null 2>&1 || :
