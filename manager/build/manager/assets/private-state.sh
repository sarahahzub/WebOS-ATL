# Application state belongs to the app UID. Only the ART cache stays at the
# manager-visible path for startup optimization, runtime updates and USB moves.
P=$R/private
private_state() (
	set -e
	umask 077
	[ ! -L "$R" ] && [ ! -L "$P" ] || exit 1
	if [ ! -d "$P" ]; then mkdir "$P"; fi
	cd -P "$P"
	# Some firmware resets all of /media/developer to 0777 at boot.
	# Work on the directory we entered. Never chmod a foreign directory.
	owner=$(id -u)
	[ "$(stat -c %u .)" = "$owner" ] || exit 1
	[ ! -L .ready ] || exit 1
	if [ "$(stat -c %a .)" != 700 ]; then
		chmod 700 . || exit 1
		[ "$(stat -c %a .)" = 700 ] || exit 1
	fi
	if [ ! -f .ready ]; then
		# Rename on the same filesystem. Never copy databases or replace
		# existing state. An interrupted migration resumes on the next start.
		for path in "$R/data" "$R/home" "$R/home/.cache" "$R/home/.cache/art" data home home/.cache; do
			[ ! -L "$path" ] || exit 1
		done
		if [ -d "$R/data" ]; then
			[ ! -e data ] || exit 1
			mv "$R/data" data
		fi
		mkdir -p data home/.cache
		# Move hidden preferences too. Leave the compiled code in place.
		for from in "$R/home" "$R/home/.cache"; do
			for src in "$from"/* "$from"/.[!.]* "$from"/..?*; do
				[ -e "$src" ] || [ -L "$src" ] || continue
				case "$src" in "$R/home/.cache"|"$R/home/.cache/art") continue;; esac
				dst=${src#"$R/"}
				[ ! -e "$dst" ] && [ ! -L "$dst" ] || exit 1
				mv "$src" "$dst"
			done
		done
		(umask 022; mkdir -p "$R/home/.cache/art")
		if [ ! -L home/.cache/art ]; then ln -s "$R/home/.cache/art" home/.cache/art; fi
		(set -C; : > .ready)
	fi
	# WebView stores cookies here. Keep its log files outside the profile
	# so the manager can still produce reports.
	[ ! -L "$R/cbe" ] && [ ! -L "$R/cbe/user-data" ] || exit 1
	if [ -d "$R/cbe/user-data" ]; then
		(cd -P "$R/cbe/user-data"; [ "$(stat -c %u .)" = "$owner" ] || exit 1; chmod 700 .)
	fi
	[ -d data ] && [ ! -L data ] && [ -d home ] && [ ! -L home ]
)
private_state
if [ "$?" -ne 0 ]; then
	echo "ATL: cannot open private app storage" >&2
	toast "ATL WebOS: $(title) cannot write to its folder. Restart the TV, then open it again."
	exit 1
fi
