# logs stay bounded while the app runs: above LIM (512 KB, 2 MB with extra logging) the last LIM go to <log>.1 and
# the log is emptied in place (the writers append, so they go on at its start)
trim() { for f in "$R/app.log" "$R/shim.log" "$R/vdec.log"; do
	[ -f "$f" ] && [ "$(wc -c < "$f")" -gt "${LIM:-524288}" ] && tail -c "${LIM:-524288}" "$f" > "$f.1" && : > "$f"
done; }
