#!/bin/sh
# SPDX-License-Identifier: GPL-2.0
# Copyright (C) 2026 0xweird0
# https://github.com/0xweird0/sm-t585-linux

I=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
L=$(dirname "$I")
CONF=$L/bootmenu.conf
T=$L/tmp
H=$T/helper
R=$H/target
IMG=$T/new.img
KREL=$(uname -r)
MAX_GB=20
NEED_GB=4
STEPS="check net helper image base ours packages desktop mesa swap user modem extra finish"
MESA_URL=https://github.com/0xweird0/mesa-t830-fix/releases/latest/download
P=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin

say() { printf '\n\033[7m %s \033[0m\n' "$*"; }
die() { printf '\n%s\n' "$*" >&2; exit 1; }

field() {
	awk -F'|' -v n="$2" -v a="$3" -v b="$4" '
		/^#/ { next }
		{ for (i = 1; i <= NF; i++) { sub(/^[ \t]+/, "", $i); sub(/[ \t]+$/, "", $i) } }
		$1 == a && (b == "" || $2 == b) { print $n; exit }' "$I/$1"
}
link() { field links.txt "$1" "$DISTRO"; }
packages() { field shell.txt 3 "$DISTRO" "$1"; }
offered() { awk -F'|' -v d="$DISTRO" -v w="$1" '
	{ gsub(/[ \t]/, "", $1); gsub(/[ \t]/, "", $2) }
	$1 == d && $2 == w { f = 1 } END { exit !f }' "$I/shell.txt"; }
ids() {
	case $1 in
	distro) awk -F'|' '!/^#/ && NF > 3 { gsub(/[ \t]/, "", $1); if ($1 != "helper") print $1 }' "$I/links.txt" ;;
	*) for x in $(awk -F'|' -v k="$1" '{ gsub(/[ \t]/, "", $1); gsub(/[ \t]/, "", $2) }
			$1 == k { print $2 }' "$I/shell.txt"); do
		offered "$x" && echo "$x"
	   done ;;
	esac
}
name_of() {
	[ -n "$2" ] || { echo "-"; return; }
	if [ "$1" = distro ]; then field links.txt 2 "$2"; else field shell.txt 3 "$1" "$2"; fi
}

conf_get() { sed -n "s/^$1=//p" "$CONF" 2>/dev/null | tail -n 1 | tr -d '\r'; }
conf_set() {
	( umask 077
	  { grep -v "^$1=" "$CONF" 2>/dev/null; printf '%s=%s\n' "$1" "$2"; } > "$CONF.new" ) &&
		mv "$CONF.new" "$CONF"
}

choose() {
	printf '\033[2J\033[H'
	say "$1"; echo
	n=0
	for x in $(ids "$2"); do
		n=$((n + 1))
		printf '  %2d  %s\n' "$n" "$(name_of "$2" "$x")"
	done
	while :; do
		printf '\nNumber: '; read -r a || exit 1
		n=0
		for x in $(ids "$2"); do
			n=$((n + 1))
			[ "$a" = "$n" ] && { REPLY_ID=$x; return; }
		done
	done
}

best_login() {
	case $DESK in
	none) echo ""; return ;;
	phosh) set -- phrog auto ;;
	gnome) set -- gdm auto ;;
	plamo | plasma) set -- sddm auto ;;
	cosmic) set -- gdm auto ;;
	*) set -- lightdm auto ;;
	esac
	offered "$1" && echo "$1" || echo "$2"
}

ask_size() {
	while :; do
		printf '\nSize of the image in GB, from 4 to %s. Free now: %s GB.\n' "$MAX_GB" "$(free_gb)"
		echo "It takes only the space that is really used,"
		echo "and grows up to this size."
		printf 'GB: '; read -r a || exit 1
		case $a in '' | *[!0-9]* | ????*) continue ;; esac
		[ "$a" -ge 4 ] && [ "$a" -le "$MAX_GB" ] || { echo "From 4 to $MAX_GB, please."; continue; }
		SIZE=$a
		[ "$a" -le "$(free_gb)" ] || {
			printf '\nThat is more than is free now. It works, but keep space free:\n'
			echo "a full tablet can damage the files in the image."
			printf 'Enter = okay '; read -r a
		}
		return
	done
}

ask_user() {
	while :; do
		printf '\nUser name (small letters and digits): '; read -r a || exit 1
		case $a in
		'' | [!a-z]* | *[!a-z0-9_-]* | root) echo "Not possible." ;;
		*) [ ${#a} -le 30 ] && { USER_NAME=$a; break; } ;;
		esac
	done
	echo "Phosh and other touch screens unlock with digits only: a PIN is best there."
	while :; do
		stty -echo; printf 'Password: '; read -r a; printf '\nAgain: '; read -r b; stty echo; echo
		[ -n "$a" ] && [ "$a" = "$b" ] && break
		echo "Not the same, or empty."
	done
	HASH=$(printf '%s\n' "$a" | make_hash) && [ -n "$HASH" ] || { HASH=; echo "Could not store the password."; }
	a=; b=
}
make_hash() {
	if busybox mkpasswd --help >/dev/null 2>&1; then busybox mkpasswd -m sha512 -P 0
	else openssl passwd -6 -stdin; fi
}

TAB=$(printf '\t')
ask_wifi() {
	while :; do
		printf '\033[2J\033[H'
		say "Wi-Fi"
		nets=; n=0; net=; kind=
		if command -v wifiscan >/dev/null; then
			printf '\nSearching for networks...'
			nets=$(wifiscan | head -n 15)
			printf '\r                         \r'
		fi
		if [ -n "$nets" ]; then
			printf '%s\n' "$nets" | awk -F'\t' '{
				s = $1 > -60 ? "strong" : $1 > -75 ? "good" : "weak"
				k = $2 == "open" ? ", no password" : $2 == "other" ? ", not possible here" : ""
				sub(/^[^\t]*\t[^\t]*\t/, "")
				printf "  %2d  %s  (%s%s)\n", NR, $0, s, k }'
		else
			echo "No networks found."
		fi
		printf '\n   h  Hidden network: type its name\n   r  Search again\n   q  Back\n'
		printf '\nNumber or letter: '; read -r a || exit 1
		case $a in
		q) return ;;
		h)
			printf '\nWi-Fi name, big and small letters count: '; IFS= read -r net || exit 1
			[ -n "$net" ] || continue
			kind=hidden ;;
		'' | *[!0-9]*) continue ;;
		*)
			line=$(printf '%s\n' "$nets" | awk -v n="$a" 'NR == n + 0')
			[ -n "$line" ] || continue
			line=${line#*"$TAB"}
			kind=${line%%"$TAB"*}
			net=${line#*"$TAB"}
			[ "$kind" != other ] || { echo "Only networks with a normal WPA2 password, or without one."; sleep 3; continue; } ;;
		esac
		b=
		while [ "$kind" != open ]; do
			[ "$kind" = hidden ] && echo "No password: only press Enter."
			printf 'Password of %s (you see it): ' "$net"; IFS= read -r b || exit 1
			[ -z "$b" ] && break
			[ ${#b} -ge 8 ] && [ ${#b} -le 63 ] && break
			echo "A Wi-Fi password has 8 to 63 letters."
		done
		[ "$kind" = password ] && [ -z "$b" ] && continue
		conf_set wifiname "$net" && conf_set password "$b"
		WIFI_NEW=1
		return
	done
}

ask_zone() {
	printf '\nTime zone, like Africa/Cairo or Europe/Berlin: '; read -r a || exit 1
	case $a in '' | /* | *..* | *[!A-Za-z0-9/_+-]*) echo "Not possible."; sleep 1 ;; *) ZONE=$a ;; esac
}

ask_file() {
	printf '\nName in the boot menu (letters, digits, -): '; read -r a || exit 1
	case $a in '' | *[!A-Za-z0-9-]*) echo "Not possible."; sleep 1 ;; *) FILE=$a ;; esac
}

ask_host() {
	printf '\nName of the tablet in the network (small letters, digits, -): '; read -r a || exit 1
	case $a in
	'' | -* | *- | *[!a-z0-9-]*) echo "Not possible."; sleep 1 ;;
	*) if [ ${#a} -le 63 ]; then HOST=$a; else echo "Too long."; sleep 1; fi ;;
	esac
}

language_name() { n=$(field languages.txt 2 "$LOCALE"); echo "${n:-$LOCALE}"; }

# Asks for a line of languages.txt or an own answer, in REPLY_ID
ask_line() {
	printf '\033[2J\033[H'
	say "$1"; echo
	awk -F'|' -v f="$2" '!/^#/ && NF > 2 {
		for (i = 1; i <= NF; i++) { sub(/^[ \t]+/, "", $i); sub(/[ \t]+$/, "", $i) }
		printf "  %2d  %-22s %s\n", ++n, $2, $f }' "$I/languages.txt"
	printf '\n%s\nNumber: ' "$3"; read -r a || exit 1
	case $a in
	'') return 1 ;;
	*[!0-9]*) REPLY_ID=$a ;;
	*) REPLY_ID=$(awk -F'|' -v f="$2" -v w="$a" '!/^#/ && NF > 2 && ++n == w + 0 {
		gsub(/[ \t]/, "", $f); print $f }' "$I/languages.txt") ;;
	esac
	[ -n "$REPLY_ID" ]
}

ask_language() {
	ask_line "Which language?" 1 "Another one: type it, like fi_FI." || return
	case $REPLY_ID in
	[a-z][a-z]_[A-Z][A-Z]) ;;
	*) echo "Not possible."; sleep 1; return ;;
	esac
	LOCALE=$REPLY_ID
	k=$(field languages.txt 3 "$LOCALE"); KEYS=${k:-us}
}

ask_keys() {
	ask_line "Which keyboard?" 3 "Another one: type it, like us,fi." || return
	case $REPLY_ID in
	*[!a-z,]* | ,* | *, | *,,*) echo "Not possible."; sleep 1 ;;
	*) KEYS=$REPLY_ID ;;
	esac
}

# Each line of the list: name, MB, what it is. The package manager checks the
# signatures later, this list is only for the search.
read_list() {
	case $(link 6) in
	apt) awk '
		function out() { if (n != "") printf "%s\t%d\t%s\n", n, (s + 1023) / 1024, d; n = s = d = "" }
		/^Package: /        { out(); n = $2 }
		/^Installed-Size: / { s = $2 }
		/^Description: /    { d = substr($0, 14) }
		END { out() }' "$1" ;;
	apk) tar xOf "$1" APKINDEX | awk '
		function out() { if (n != "") printf "%s\t%d\t%s\n", n, (s + 1048575) / 1048576, d; n = s = d = "" }
		/^P:/ { n = substr($0, 3) }
		/^I:/ { s = substr($0, 3) }
		/^T:/ { d = substr($0, 3) }
		/^$/  { out() }
		END { out() }' ;;
	pacman) tar xOf "$1" | awk '
		function out() { if (n != "") printf "%s\t%d\t%s\n", n, (s + 1048575) / 1048576, d; n = s = d = "" }
		/^%[A-Z0-9]+%$/ { k = $0; next }
		$0 == "" { next }
		k == "%NAME%"  { out(); n = $0 }
		k == "%DESC%"  { d = $0 }
		k == "%ISIZE%" { s = $0 }
		END { out() }' ;;
	dnf) awk '
		function out() { if (n != "") printf "%s\t%d\t%s\n", n, (s + 1048575) / 1048576, d; n = s = d = "" }
		/<package type/ { out() }
		/^ *<name>/     { gsub(/^ *<name>|<\/name>.*/, ""); n = $0 }
		/^ *<summary>/  { gsub(/^ *<summary>|<\/summary>.*/, ""); gsub(/&amp;/, "\\&"); d = $0 }
		/^ *<size /     { sub(/.* installed="/, ""); sub(/".*/, ""); s = $0 }
		END { out() }' "$1" ;;
	esac
}

# The address of Arch sends you to any mirror, and some do not answer
ARCH_MIRRORS="hu.mirror.archlinuxarm.org dk.mirror.archlinuxarm.org fl.us.mirror.archlinuxarm.org"

# wget -T counts only silence, so a slow download goes on
get_file() {
	for host in "" $ARCH_MIRRORS; do
		u=$1
		case $1 in
		http://mirror.archlinuxarm.org/*) [ -z "$host" ] || u=http://$host/${1#http://*/} ;;
		esac
		[ "$host" = "" ] || echo "No answer. Trying again: $(echo "$u" | cut -d/ -f3)"
		rm -f "$2"
		wget -T 15 -O "$2" "$u" && return 0
	done
	rm -f "$2"
	return 1
}

fetch_list() {
	LIST=$T/packages.$DISTRO
	[ ! -s "$LIST" ] || return 0
	mkdir -p "$T"
	if ! online; then
		( step_net ) || return 1
		WIFI_NEW=
	fi
	printf '\nDownloading the package list of %s ...\n' "$(name_of distro "$DISTRO")"
	rm -f "$LIST.new"
	urls=$(link 7)
	if [ "$(link 6)" = dnf ]; then
		get_file "$urls/repodata/repomd.xml" "$T/list.packed" || return 1
		x=$(sed -n 's/.*href="\([^"]*primary\.xml\.[a-z]*\)".*/\1/p' "$T/list.packed" | head -n 1)
		[ -n "$x" ] || return 1
		urls=$urls/$x
	fi
	for u in $urls; do
		get_file "$u" "$T/list.packed" || return 1
		echo "Reading it ..."
		case $u in
		*.zst) command -v zstd >/dev/null || return 2; zstd -dcq "$T/list.packed" > "$T/list" || return 1 ;;
		*) gunzip -c < "$T/list.packed" > "$T/list" || return 1 ;;
		esac
		read_list "$T/list" | tr -d '\000-\010\013-\037\177' >> "$LIST.new"
	done
	rm -f "$T/list" "$T/list.packed"
	[ -s "$LIST.new" ] && mv "$LIST.new" "$LIST"
}

# Best first: the same name, the start of a name, in a name, in the description
search_list() {
	awk -F'\t' -v q="$1" '
	BEGIN { n = split(q, w, " ") }
	{
		name = tolower($1); all = name " " tolower($3)
		for (i = 1; i <= n; i++) if (!index(all, w[i])) next
		r = name == q ? 0 : index(name, w[1]) == 1 ? 2 : index(name, w[1]) ? 3 : 4
		if (name ~ /-(dev|devel|doc|docs|dbg|debug|data|common|lang|openrc|pyc)$/ ||
		    name ~ /-(l10n|i18n|lang|langpack|locale|help)-/ ||
		    (name ~ /^lib/ && name !~ /^libreoffice/ && index(q, "lib") != 1)) r += 4
		printf "%d\t%03d\t%s\n", r, length(name), $0
	}' "$LIST" | sort -t "$TAB" -k1,1n -k2,2n -k3,3 | cut -f3- | awk -F'\t' '!seen[$1]++'
}

is_chosen() { case " $EXTRA " in *" $1 "*) return 0 ;; esac; return 1; }
take_out() { e=; for x in $EXTRA; do [ "$x" = "$1" ] || e="$e $x"; done; EXTRA=${e# }; }
extra_mb() {
	[ -s "$T/packages.$DISTRO" ] || { echo "?"; return; }
	awk -F'\t' -v l=" $EXTRA " 'index(l, " " $1 " ") && !s[$1]++ { m += $2 } END { print m + 0 }' "$T/packages.$DISTRO"
}

pick_packages() {
	from=1; total=$(wc -l < "$T/found")
	while :; do
		printf '\033[2J\033[H'
		say "$(link 6): $1"; echo
		sed -n "$from,$((from + 8))p" "$T/found" | while IFS=$TAB read -r p m d; do
			c=; ! is_chosen "$p" || c="  [chosen]"
			printf '%3d %-32.44s%5d MB%s\n      %.56s\n' "$from" "$p" "$m" "$c" "$d"
			from=$((from + 1))
		done
		echo
		[ "$total" -le 9 ] || echo "$total found. m = more"
		printf '==> Packages to install (eg: 1 2 3, 1-3), Enter = back\n==> '
		read -r a || exit 1
		case $a in
		'') return ;;
		m) from=$((from + 9)); [ "$from" -le "$total" ] || from=1; continue ;;
		esac
		bad=; new=
		for x in $(echo "$a" | tr ',' ' ' | tr -cd '0-9a-zA-Z -'); do
			lo=${x%%-*}; hi=${x##*-}
			case $lo$hi in *[!0-9]*) bad=1; break ;; esac
			[ -n "$lo" ] && [ -n "$hi" ] && [ ${#lo} -le 5 ] && [ ${#hi} -le 5 ] &&
				[ "$lo" -ge 1 ] && [ "$lo" -le "$hi" ] && [ "$hi" -le "$total" ] &&
				[ $((hi - lo)) -lt 30 ] || { bad=1; break; }
			new="$new $(sed -n "$lo,${hi}p" "$T/found" | cut -f1 | tr '\n' ' ')"
		done
		[ -z "$bad" ] || { echo "From 1 to $total, please."; sleep 1; continue; }
		for x in $new; do
			case $x in [!A-Za-z0-9]* | *[!A-Za-z0-9+._-]*) continue ;; esac
			is_chosen "$x" || EXTRA="${EXTRA:+$EXTRA }$x"
		done
		return
	done
}

ask_extra() {
	search=yes
	fetch_list || { [ $? = 2 ] && search=no || {
		echo "The package list could not be downloaded. Check the Wi-Fi, then try again."; sleep 3; return; }; }
	while :; do
		printf '\033[2J\033[H'
		say "More packages"; echo
		if [ $search = yes ]; then
			echo ":: Search everything in $(name_of distro "$DISTRO") ($(link 6))"
			echo "   Examples: firefox   video   office   editor"
		else
			echo ":: $(name_of distro "$DISTRO") cannot be searched here."
			echo "   Type the exact name of a package."
		fi
		echo
		if [ -n "$EXTRA" ]; then
			echo ":: Chosen: $(echo $EXTRA | wc -w), about $(extra_mb) MB, and what they need"
			echo; echo "$EXTRA" | fold -s -w 56 | sed 's/^/   /'
		else
			echo ":: Chosen: nothing yet"
		fi
		printf '\n   -name   takes one out again\n   Enter   done\n\n==> Search: '
		read -r a || exit 1
		a=$(printf '%s' "$a" | tr 'A-Z' 'a-z' | tr -cd 'a-z0-9 +._-' | sed 's/^ *//; s/ *$//')
		case $a in
		'') return ;;
		-*) take_out "${a#-}"; continue ;;
		esac
		if [ $search = no ]; then
			case $a in *' '*) ;; *) is_chosen "$a" || EXTRA="${EXTRA:+$EXTRA }$a" ;; esac
			continue
		fi
		search_list "$a" > "$T/found"
		if [ -s "$T/found" ]; then pick_packages "$a"
		else echo "Nothing found for: $a"; sleep 1; fi
	done
}

ram_mb() { awk '/^MemTotal/ { print int($2 / 1024) }' /proc/meminfo; }

swap_name() {
	case $SWAP in
	zram) echo "zram, $SWAP_MB MB" ;;
	file) echo "File, $SWAP_MB MB" ;;
	*) echo "No swap" ;;
	esac
}

ask_swap() {
	printf '\033[2J\033[H'
	say "Swap"
	cat <<EOF

Swap helps when the $(ram_mb) MB of RAM are full. Without it apps can crash.

   1  zram, compressed in the RAM (recommended)
      Fast, and does not wear the storage.
   2  File on the storage
      Slower, takes space in the image, and wears the storage.
   3  No swap
EOF
	while :; do
		printf '\nNumber: '; read -r a || exit 1
		case $a in
		1) SWAP=zram; best=$(($(ram_mb) * 5 / 4)); max=$(($(ram_mb) * 2)); break ;;
		2) SWAP=file; best=2048; max=4096; break ;;
		3) SWAP=none; SWAP_MB=0; return ;;
		esac
	done
	while :; do
		printf '\nSize in MB, from 256 to %s. Enter = %s: ' "$max" "$best"; read -r a || exit 1
		case $a in '') SWAP_MB=$best; return ;; *[!0-9]* | ??????*) continue ;; esac
		[ "$a" -ge 256 ] && [ "$a" -le "$max" ] && { SWAP_MB=$a; return; }
	done
}

ask_mesa() {
	printf '\033[2J\033[H'
	say "Patched Mesa"
	cat <<'EOF'

Mesa is the graphics driver of the distro. The normal one has bugs on this
GPU (Mali-T830): missing text and black boxes, for example in Firefox.

The patched one is downloaded from
github.com/0xweird0/mesa-t830-fix, always the newest release.
It goes to /usr/lib/mt830. The normal Mesa stays, and you can go back with
  sudo sh /usr/lib/mt830/setup.sh off
EOF
	while :; do
		printf '\nInstall the patched Mesa? y/n: '; read -r a || exit 1
		case $a in y | Y | yes) MESA=yes; return ;; n | N | no) MESA=no; return ;; esac
	done
}

free_gb() { df -k "$L" | awk 'END { print int($(NF - 2) / 1048576) }'; }

ask_all() {
	DISTRO=; DESK=; LOGIN=; SIZE=8; USER_NAME=; HASH=; ZONE=UTC; FILE=; SSH=no; MODEM=yes; WIFI_NEW=
	SWAP=zram; SWAP_MB=$(($(ram_mb) * 5 / 4)); MESA=no
	LOCALE=en_US; KEYS=us; HOST=; EXTRA=
	choose "Which distro?" distro; DISTRO=$REPLY_ID; FILE=$DISTRO
	choose "Which desktop?" desktop; DESK=$REPLY_ID; LOGIN=$(best_login)
	[ "$DESK" = none ] && SSH=yes
	ask_swap
	[ "$DESK" = none ] || ask_mesa
	[ -n "$(conf_get wifiname)" ] || online || ask_wifi
	while :; do
		printf '\033[2J\033[H'
		say "Install a distro"
		wifi=$(conf_get wifiname)
		cat <<EOF

   1  Distro          $(name_of distro "$DISTRO")
   2  Desktop         $(name_of desktop "$DESK")
   3  Login screen    $(name_of login "$LOGIN")
   4  Image size      $SIZE GB  ($(free_gb) GB free)
   5  User            ${USER_NAME:-(not set)}
   6  Wi-Fi           ${wifi:-(not set)}
   7  Time zone       $ZONE
   8  Boot menu name  $FILE
   9  Login by SSH    $SSH
  10  SIM and modem   $MODEM
  11  Swap            $(swap_name)
  12  Patched Mesa    $MESA
  13  Language        $(language_name)
  14  Keyboard        $KEYS
  15  Tablet name     ${HOST:-$(host_from_file)}
  16  More packages   $(extra_name)

   i  Install         q  Leave, nothing is changed

EOF
		printf 'Number or letter: '; read -r a || exit 1
		case $a in
		1) old=$DISTRO; choose "Which distro?" distro; DISTRO=$REPLY_ID; FILE=$DISTRO
		   [ "$old" = "$DISTRO" ] || EXTRA=
		   offered "$DESK" || { choose "Which desktop?" desktop; DESK=$REPLY_ID; }
		   LOGIN=$(best_login) ;;
		2) choose "Which desktop?" desktop; DESK=$REPLY_ID; LOGIN=$(best_login) ;;
		3) [ "$DESK" = none ] || { choose "Which login screen?" login; LOGIN=$REPLY_ID; } ;;
		4) ask_size ;;
		5) ask_user ;;
		6) ask_wifi ;;
		7) ask_zone ;;
		8) ask_file ;;
		9) [ "$SSH" = yes ] && SSH=no || SSH=yes ;;
		10) [ "$MODEM" = yes ] && MODEM=no || MODEM=yes ;;
		11) ask_swap ;;
		12) ask_mesa ;;
		13) ask_language ;;
		14) ask_keys ;;
		15) ask_host ;;
		16) [ -n "$(conf_get wifiname)" ] || online || ask_wifi
		    ask_extra ;;
		q) exit 0 ;;
		i)
			[ -n "$USER_NAME" ] && [ -n "$HASH" ] || { ask_user; continue; }
			[ -n "$(conf_get wifiname)" ] || online || { ask_wifi; continue; }
			[ -e "$L/images/$FILE.img" ] && { echo "$FILE is there already."; ask_file; continue; }
			return ;;
		esac
	done
}

host_from_file() { echo "$FILE" | tr 'A-Z' 'a-z' | sed 's/^-*//; s/-*$//; s/^$/t585/'; }
extra_name() {
	set -- $EXTRA
	case $# in 0) echo none ;; 1 | 2) echo "$*" ;; *) echo "$# packages, about $(extra_mb) MB" ;; esac
}

save_answers() {
	( umask 077
	  for v in DISTRO DESK LOGIN SIZE USER_NAME HASH ZONE FILE SSH MODEM SWAP SWAP_MB MESA \
		LOCALE KEYS HOST EXTRA; do
		eval "printf \"%s='%s'\\n\" $v \"\$$v\""
	  done > "$T/answers" )
}

mounted() { grep -q " $1 " /proc/mounts; }

mount_all() {
	[ -d "$H/bin" ] || return 0
	mounted "$H/proc" || mount -t proc proc "$H/proc"
	mounted "$H/dev" || mount -o bind /dev "$H/dev"
	cp /etc/resolv.conf "$H/etc/resolv.conf"
	[ -s "$T/formatted" ] || return 0
	mkdir -p "$R"
	if ! mounted "$R"; then
		[ -e /dev/loop-control ] || mknod /dev/loop-control c 10 237
		mount -o loop "$IMG" "$R"
	fi
	mkdir -p "$R/dev" "$R/proc" "$R/sys" "$R/run"
	mounted "$R/proc" || mount -t proc proc "$R/proc"
	mounted "$R/sys" || mount -o bind /sys "$R/sys"
	mounted "$R/dev" || mount -o bind /dev "$R/dev"
	mounted "$R/dev/pts" || mount -o bind /dev/pts "$R/dev/pts"
	mounted "$R/run" || mount -t tmpfs tmpfs "$R/run"
}

stop_inside() {
	mounted "$R" || return 0
	pids=$(ls -l /proc/[0-9]*/root 2>/dev/null | awk -v r="$R" '
		$NF == r { split($(NF - 2), a, "/"); print a[3] }')
	[ -n "$pids" ] || return 0
	kill $pids 2>/dev/null || true
	sleep 1
}

umount_all() {
	stop_inside
	for m in $(awk -v t="$H/" 'index($2, t) == 1 { print $2 }' /proc/mounts | sort -r); do
		umount "$m" 2>/dev/null || { sleep 2; umount "$m" || return 1; }
	done
	! grep -q " $H/" /proc/mounts
}

helper() { chroot "$H" /usr/bin/env -i HOME=/root TERM=linux PATH=$P "$@"; }
inside() { chroot "$R" /usr/bin/env -i HOME=/root TERM=linux PATH=$P LANG=C.UTF-8 \
	DEBIAN_FRONTEND=noninteractive "$@"; }

online() { ip route 2>/dev/null | grep -q ^default || route -n 2>/dev/null | grep -q '^0\.0\.0\.0'; }

step_check() {
	[ -d "$L/modules/$KREL" ] || die "No $L/modules/$KREL: copy the modules of this boot image there."
	[ "$(free_gb)" -ge "$NEED_GB" ] || die "Not enough space: $(free_gb) GB free, $NEED_GB GB needed."
	level=; plugged=0
	for p in /sys/class/power_supply/*; do
		case $(cat "$p/type" 2>/dev/null) in
		Battery) level=$(cat "$p/capacity" 2>/dev/null) ;;
		*) [ "$(cat "$p/online" 2>/dev/null)" = 1 ] && plugged=1 ;;
		esac
	done
	echo "Battery: ${level:-?} %, charger: $([ $plugged = 1 ] && echo in || echo not in)"
	[ "$plugged" = 1 ] || [ "${level:-0}" -ge 50 ] ||
		die "Put the charger in: this can take an hour or more."
}

wifi_start() {
	name=$(conf_get wifiname); pass=$(conf_get password)
	hex=$(printf '%s' "$name" | od -An -v -tx1 | tr -d ' \n')
	( umask 077
	  { echo "ctrl_interface=DIR=/var/run/wpa_supplicant"
	    echo "network={"; echo "	ssid=$hex"; echo "	scan_ssid=1"
	    if [ -n "$pass" ]; then printf '\tpsk="%s"\n\tkey_mgmt=WPA-PSK\n' "$pass"
	    else echo "	key_mgmt=NONE"; fi
	    echo "}"; } > /etc/wpa_supplicant.conf )
	kill "$(cat /var/run/wpa_supplicant.pid 2>/dev/null)" 2>/dev/null; sleep 1
	wpa_supplicant -B -Dnl80211 -iwlan0 -c/etc/wpa_supplicant.conf \
		-P/var/run/wpa_supplicant.pid -f/var/log/wpa_supplicant.log
	busybox pgrep udhcpc >/dev/null || udhcpc -i wlan0 -s /etc/udhcpc.script -b
}

step_net() {
	if [ -e /etc/udhcpc.script ] && [ -x /bin/wpa_supplicant ]; then
		printf 'Waiting for Wi-Fi'
		n=0
		while [ ! -s /var/run/wpa_supplicant.pid ] && [ $n -lt 40 ]; do printf .; sleep 1; n=$((n + 1)); done
		[ -z "$WIFI_NEW" ] || wifi_start
	fi
	n=0
	until online; do
		[ $n -lt 60 ] || die "No Wi-Fi. Check wifiname= and password=: nano $CONF"
		printf .; sleep 1; n=$((n + 1))
	done
	echo " online"
	if command -v ntpd >/dev/null && [ -e /etc/udhcpc.script ]; then
		timeout 30 ntpd -n -q -p pool.ntp.org >/dev/null 2>&1 || true
	fi
	date
	[ "$(date +%Y)" -ge 2026 ] || die "The date is wrong. Set it: date -s '2026-12-31 12:00'"
}

step_helper() {
	url=$(field links.txt 4 helper)
	umount_all || die "Something in $H is still in use."
	rm -rf "$H"; mkdir -p "$H"
	wget -O "$T/helper.tar.gz" "$url"
	echo "$(field links.txt 5 helper)  $T/helper.tar.gz" | sha256sum -c -
	tar xzf "$T/helper.tar.gz" -C "$H"
	rm "$T/helper.tar.gz"
	mount_all
	helper apk add --no-cache coreutils curl ca-certificates e2fsprogs tar xz zstd gnupg \
		debootstrap debian-archive-keyring
}

step_image() {
	umount_all || die "The old image is still in use."
	rm -f "$IMG" "$T/formatted"
	mount_all
	truncate -s "${SIZE}G" "$IMG"
	mkdir -p "$H/work"
	mount -o bind "$T" "$H/work"
	helper mkfs.ext4 -q -F -L "$FILE" /work/new.img
	umount "$H/work"
	echo yes > "$T/formatted"
	mount_all
}

step_base() {
	url=$(link 4); check=$(link 5)
	[ -z "$(ls -A "$R" | grep -vxE 'lost\+found|dev|proc|sys|run')" ] || step_image
	case $(link 3) in
	debootstrap)
		helper debootstrap --arch=arm64 --variant=minbase \
			--keyring=/usr/share/keyrings/debian-archive-keyring.gpg \
			"${url#* }" /target "${url% *}"
		cat > "$R/etc/apt/sources.list" <<-EOF
		deb ${url% *} ${url#* } main contrib non-free-firmware
		deb ${url% *} ${url#* }-updates main contrib non-free-firmware
		deb ${url% *}-security ${url#* }-security main contrib non-free-firmware
		EOF
		;;
	apk)
		helper apk add --root /target --initdb --arch aarch64 --keys-dir /etc/apk/keys \
			--repository "$url/main" --repository "$url/community" --no-cache alpine-base
		mkdir -p "$R/etc/apk"
		printf '%s\n' "$url/main" "$url/community" > "$R/etc/apk/repositories"
		;;
	tar | oci)
		rm -rf "$R/.download"; mkdir -p "$R/.download"
		helper curl -fL --retry 5 --retry-all-errors -o /target/.download/base "$url"
		case $check in
		sig:*)
			helper curl -fL -o /target/.download/base.sig "$url.sig"
			cp "$I/keys/${check#sig:}.gpg" "$H/tmp/key.gpg"
			helper gpgv --keyring /tmp/key.gpg /target/.download/base.sig /target/.download/base
			;;
		*)	echo "$check  /target/.download/base" | helper sha256sum -c - ;;
		esac
		if [ "$(link 3)" = oci ]; then
			mkdir -p "$R/.download/oci"
			helper tar -xJf /target/.download/base -C /target/.download/oci
			big=$(ls -S "$R/.download/oci/blobs/sha256" | head -n 1)
			mv "$R/.download/oci/blobs/sha256/$big" "$R/.download/base"
		fi
		echo "Unpacking"
		helper tar --numeric-owner --xattrs --xattrs-include='*' -xpf /target/.download/base -C /target
		rm -rf "$R/.download"
		;;
	*)	die "links.txt: unknown kind $(link 3)" ;;
	esac
	for f in "$R"/etc/systemd/system/*; do
		[ "$(readlink "$f")" != /dev/null ] || rm "$f"
	done
	mount_all
}

lib_dir() { [ -L "$R/lib" ] && echo "$R/usr/lib" || echo "$R/lib"; }

# The video chip needs a file of Samsung. Android on this tablet has it.
video_firmware() {
	fw=$(lib_dir)/firmware/s5p-mfc-v10.fw sys=
	[ ! -s "$fw" ] || return 0
	for p in /sys/class/block/mmcblk0p*; do
		grep -qx PARTNAME=SYSTEM "$p/uevent" && sys=/dev/${p##*/}
	done
	mkdir -p "$T/android" "${fw%/*}"
	if [ -n "$sys" ] && mount -t ext4 -o ro,noload "$sys" "$T/android" 2>/dev/null; then
		for f in system/vendor/firmware vendor/firmware system/etc/firmware etc/firmware; do
			f=$T/android/$f/mfc_fw.bin
			[ -f "$f" ] && [ ! -L "$f" ] && [ "$(wc -c < "$f")" -gt 100000 ] || continue
			cp "$f" "$fw.new" && chmod 644 "$fw.new" && chown 0:0 "$fw.new" && mv "$fw.new" "$fw" && break
			rm -f "$fw.new"
		done
		umount "$T/android"
	fi
	rmdir "$T/android" 2>/dev/null || true
	if [ -s "$fw" ]; then echo "Copied the video firmware from Android."
	else echo "WARNING: no video firmware in Android. Videos play without the video chip."; fi
}

# Some logins read only /etc/environment.
video_settings() {
	v=$(sed -n 's/^export //p' "$R/etc/profile.d/t585-video.sh")
	grep -qxF "$v" "$R/etc/environment" 2>/dev/null || echo "$v" >> "$R/etc/environment"
}

step_ours() {
	mkdir -p "$(lib_dir)/modules"
	rm -rf "$(lib_dir)/modules/$KREL"
	cp -r "$L/modules/$KREL" "$(lib_dir)/modules/"
	cp -r "$I/files/common/." "$R/"
	if [ "$DISTRO" = alpine ]; then cp -r "$I/files/openrc/." "$R/"; else cp -r "$I/files/systemd/." "$R/"; fi
	mkdir -p "$(lib_dir)/firmware"
	cp -r "$I/firmware/ath10k" "$(lib_dir)/firmware/"
	video_firmware
	video_settings
	chmod 600 "$R"/etc/NetworkManager/system-connections/*
	chown -R 0:0 "$R/etc/NetworkManager" "$(lib_dir)/modules/$KREL" "$R/usr/local"
	echo "Modules for $KREL: $(find "$(lib_dir)/modules/$KREL" -name '*.ko*' | wc -l)"
}

no_services() {
	[ "$(link 6)" = apt ] || return 0
	printf '#!/bin/sh\nexit 101\n' > "$R/usr/sbin/policy-rc.d"
	chmod 755 "$R/usr/sbin/policy-rc.d"
}

pm_update() {
	case $(link 6) in
	apt)
		if [ "$DISTRO" = ubuntu ]; then
			sed -i 's/^Components:.*/Components: main universe restricted multiverse/' \
				"$R"/etc/apt/sources.list.d/*.sources 2>/dev/null || true
		fi
		inside apt-get update && inside apt-get -y dist-upgrade ;;
	pacman)
		sed -i 's/^CheckSpace/#CheckSpace/; s/^#DisableSandbox *$/DisableSandbox/' "$R/etc/pacman.conf"
		grep -q '^DisableSandbox *$' "$R/etc/pacman.conf" ||
			sed -i 's/^\[options\]/&\nDisableSandbox/' "$R/etc/pacman.conf"
		for host in $ARCH_MIRRORS; do
			grep -q "$host" "$R/etc/pacman.d/mirrorlist" ||
				echo "Server = http://$host/\$arch/\$repo" >> "$R/etc/pacman.d/mirrorlist"
		done
		inside pacman-key --init && inside pacman-key --populate archlinuxarm || return
		! inside pacman -Q linux-aarch64 >/dev/null 2>&1 ||
			inside pacman -Rns --noconfirm linux-aarch64 || return
		inside pacman -Syu --noconfirm ;;
	apk) inside apk update && inside apk upgrade ;;
	dnf) inside dnf -y upgrade ;;
	esac
}

pm_install() {
	[ $# -gt 0 ] || return 0
	case $(link 6) in
	apt) inside apt-get -y -o Dpkg::Options::=--force-confold install "$@" ;;
	pacman) inside pacman -S --noconfirm --needed $(echo "$@" | tr -d @) ;;
	apk) inside apk add "$@" ;;
	dnf) inside dnf -y install "$@" ;;
	*) die "links.txt: unknown package manager $(link 6)" ;;
	esac
}

# PipeWire 1.6 gives a camera too few picture buffers, 1.4 does not. Ours has to fit
# the C library too. For an unknown version the distro keeps its own.
camera_plugin() {
	D=$R/usr/local/lib/t585/spa
	rm -rf "$D" "$R"/etc/systemd/user/*.service.d/50-t585-camera.conf
	v=$(inside pipewire --version 2>/dev/null | sed -n 's/^Compiled with libpipewire //p')
	case $v in
	1.6.*) kind=1.6; [ "$DISTRO" != alpine ] || kind=musl ;;
	1.4.*) echo "PipeWire $v: the camera needs nothing."; return ;;
	*) kind= ;;
	esac
	if [ -z "$kind" ]; then
		echo "WARNING: PipeWire ${v:-?} is new to this installer. Camera videos can stutter."
		return
	fi
	mkdir -p "$D"
	cp -r "$I/camera/$kind/." "$I/camera/COPYING" "$D/"
	chown -R 0:0 "$R/usr/local/lib/t585"
	if [ "$DISTRO" != alpine ]; then
		for s in pipewire wireplumber; do
			mkdir -p "$R/etc/systemd/user/$s.service.d"
			cp "$I/camera/50-t585-camera.conf" "$R/etc/systemd/user/$s.service.d/"
		done
	fi
	echo "Camera part for PipeWire $v: $kind"
}

step_packages() {
	rm -f "$R/etc/resolv.conf"
	cp /etc/resolv.conf "$R/etc/resolv.conf"
	no_services
	pm_update
	pm_install $(packages common)
	camera_plugin
}

step_desktop() {
	no_services
	pm_install $(packages "$DESK")
	[ -z "$LOGIN" ] || pm_install $(packages "$LOGIN")
	[ "$DISTRO" != alpine ] || [ "$DESK" = none ] || alpine_mesa
}

get_mesa() {
	f=mesa-t830-glibc.tar.xz; [ "$DISTRO" != alpine ] || f=mesa-t830-musl.tar.xz
	rm -rf "$R/.mesa"; mkdir -p "$R/.mesa"
	for x in "$f" SHA256SUMS; do
		helper curl -fL --retry 5 --retry-all-errors -o "/target/.mesa/$x" "$MESA_URL/$x" || return 1
	done
	( cd "$R/.mesa" && grep " $f\$" SHA256SUMS | sha256sum -c - ) || return 1
	rm -rf "$R/opt/mesa-t830" "$R/usr/lib/mt830"
	helper tar -xJf "/target/.mesa/$f" -C /target || return 1
	for d in /usr/lib/mt830 /opt/mesa-t830; do
		[ -e "$R$d/setup.sh" ] || continue
		inside sh $d/setup.sh on; return
	done
	return 1
}

step_mesa() {
	[ "$MESA" = yes ] || { echo "Not wanted."; return; }
	get_mesa || echo "WARNING: no patched Mesa. The distro uses its normal one."
	rm -rf "$R/.mesa"
}

step_swap() {
	printf 'KIND=%s\nSIZE_MB=%s\n' "$SWAP" "$SWAP_MB" > "$R/etc/t585-swap.conf"
	rm -f "$R/swapfile"
	[ "$SWAP" != none ] || { echo "Not wanted."; return; }
	left=$(df -m "$R" | awk 'END { print $(NF - 2) }')
	if [ "$SWAP" = file ] && [ "$left" -lt $((SWAP_MB + 1024)) ]; then
		echo "WARNING: only $left MB free in the image. Using zram, not a file."
		SWAP=zram; SWAP_MB=$(($(ram_mb) * 5 / 4))
		printf 'KIND=%s\nSIZE_MB=%s\n' "$SWAP" "$SWAP_MB" > "$R/etc/t585-swap.conf"
	fi
	if [ "$SWAP" = file ]; then
		( umask 077; dd if=/dev/zero of="$R/swapfile" bs=1M count="$SWAP_MB" )
		inside mkswap /swapfile
	fi
	enable t585-swap
	swap_name
}

MESA_VERSION=25.1.9-r0
MESA_FROM=https://dl-cdn.alpinelinux.org/alpine/v3.22
alpine_mesa() {
	old="--repository $MESA_FROM/main --repository $MESA_FROM/community"
	new=
	for p in $(inside apk info | grep -xE 'mesa|mesa-(dri-gallium|egl|gles|gbm|gl)'); do
		new="$new $p=$MESA_VERSION"
	done
	[ -n "$new" ] || return 0
	inside apk update $old
	inside apk add $old $new ||
		echo "WARNING: no Mesa $MESA_VERSION. Apps may show black areas."
}

has_unit() { [ -e "$R/usr/lib/systemd/system/$1.service" ] || [ -e "$R/etc/systemd/system/$1.service" ] || [ -e "$R/lib/systemd/system/$1.service" ]; }

enable() {
	for s; do
		if [ "$DISTRO" = alpine ]; then
			[ -e "$R/etc/init.d/$s" ] && inside rc-update add "$s" "${LEVEL:-default}"
		else
			has_unit "$s" && inside systemctl enable "$s.service"
		fi
	done
	return 0
}

login_screen() {
	dm=$(field shell.txt 4 login "$LOGIN")
	mkdir -p "$R/etc/greetd" "$R/etc/sddm.conf.d" "$R/etc/lightdm/lightdm-gtk-greeter.conf.d"
	case $LOGIN in
	auto)
		cmd=$(field shell.txt 4 desktop "$DESK")
		if [ "$(field shell.txt 5 desktop "$DESK")" = x11 ]; then cmd="startx /usr/bin/$cmd"
		elif ! grep -q dbus "$R/usr/bin/$cmd" 2>/dev/null; then cmd="dbus-run-session $cmd"; fi
		greeter=
		for u in _greetd greetd greeter; do
			! grep -q "^$u:" "$R/etc/passwd" || greeter=$u
		done
		[ -n "$greeter" ] || die "greetd was not installed."
		cat > "$R/etc/greetd/config.toml" <<-EOF
		[terminal]
		vt = 7

		# Starts the desktop without asking. After a logout there is a login.
		[initial_session]
		command = "$cmd"
		user = "$USER_NAME"

		[default_session]
		command = "agreety --cmd '$cmd'"
		user = "$greeter"
		EOF
		;;
	phrog)
		has_unit phrog && dm=phrog
		[ "$DISTRO" != alpine ] || [ ! -e "$R/etc/phrog/greetd-config.toml" ] ||
			echo 'cfgfile="/etc/phrog/greetd-config.toml"' > "$R/etc/conf.d/greetd"
		;;
	sddm)
		printf '[General]\nInputMethod=qtvirtualkeyboard\n' > "$R/etc/sddm.conf.d/t585-keyboard.conf" ;;
	lightdm)
		kb=onboard; [ -e "$R/usr/bin/onboard" ] || kb=florence
		printf '[greeter]\nkeyboard='$kb'\na11y-states=+keyboard\n' \
			> "$R/etc/lightdm/lightdm-gtk-greeter.conf.d/t585-keyboard.conf" ;;
	gdm)	has_unit gdm3 && dm=gdm3 ;;
	esac
	if [ "$DISTRO" = alpine ]; then enable "$dm"; return; fi
	has_unit "$dm" || die "The login screen $dm was not installed."
	unit=$(cd "$R" && ls usr/lib/systemd/system/$dm.service etc/systemd/system/$dm.service 2>/dev/null | head -n 1)
	ln -sf "/$unit" "$R/etc/systemd/system/display-manager.service"
	[ ! -d "$R/etc/X11" ] || inside sh -c "command -v $dm" > "$R/etc/X11/default-display-manager" || true
}

step_user() {
	if [ "$DISTRO" = arch ] && inside id alarm >/dev/null 2>&1; then
		inside userdel -r alarm
	fi
	inside usermod -p '!' root
	inside id "$USER_NAME" >/dev/null 2>&1 || inside useradd -m -s /bin/bash "$USER_NAME"
	printf '%s:%s\n' "$USER_NAME" "$HASH" | inside chpasswd -e
	for g in sudo wheel video audio input render netdev plugdev bluetooth dialout seat feedbackd; do
		! grep -q "^$g:" "$R/etc/group" || inside usermod -aG "$g" "$USER_NAME"
	done
	mkdir -p "$R/etc/sudoers.d"
	echo '%wheel ALL=(ALL:ALL) ALL' > "$R/etc/sudoers.d/10-wheel"
	chmod 440 "$R/etc/sudoers.d/10-wheel"

	[ -n "$HOST" ] || HOST=$(host_from_file)
	echo "$HOST" > "$R/etc/hostname"
	printf '127.0.0.1\tlocalhost %s\n::1\tlocalhost\n' "$HOST" > "$R/etc/hosts"
	echo "# The boot menu mounts the root file system." > "$R/etc/fstab"
	[ -e "$R/usr/share/zoneinfo/$ZONE" ] || { echo "No time zone $ZONE, using UTC."; ZONE=UTC; }
	ln -sf "/usr/share/zoneinfo/$ZONE" "$R/etc/localtime"
	echo "$ZONE" > "$R/etc/timezone"
	set_language
	set_keys
	[ ! -e "$R/etc/selinux/config" ] || sed -i 's/^SELINUX=.*/SELINUX=disabled/' "$R/etc/selinux/config"
	inside depmod "$KREL"

	name=$(conf_get wifiname); pass=$(conf_get password)
	if [ -n "$name" ]; then
		( umask 077
		  { printf '[connection]\nid=home\ntype=wifi\n\n[wifi]\nmode=infrastructure\nssid='
		    printf '%s' "$name" | od -An -v -tu1 | tr -s ' \n' '\n' | sed -n 's/^\([0-9][0-9]*\)$/\1;/p' | tr -d '\n'
		    echo
		    if [ -n "$pass" ]; then
			printf '\n[wifi-security]\nkey-mgmt=wpa-psk\npsk='
			printf '%s' "$pass" | sed 's/\\/\\\\/g; s/^ /\\s/'
			echo
		    fi
		    printf '\n[ipv4]\nmethod=auto\n\n[ipv6]\nmethod=auto\n'
		  } > "$R/etc/NetworkManager/system-connections/home.nmconnection" )
	fi

	if [ "$DISTRO" = alpine ]; then
		for s in devfs dmesg udev udev-trigger udev-settle; do LEVEL=sysinit enable $s; done
		for s in hwclock modules sysctl hostname bootmisc syslog; do LEVEL=boot enable $s; done
		for s in mount-ro killprocs savecache; do LEVEL=shutdown enable $s; done
		enable dbus elogind polkit bluetooth networkmanager modemmanager chronyd udev-postmount t585-audio t585-clock
	else
		enable NetworkManager ModemManager bluetooth t585-audio t585-clock
		if has_unit chronyd; then enable chronyd; else enable systemd-timesyncd; fi
		[ "$DISTRO" != ubuntu ] || : > "$R/etc/NetworkManager/conf.d/10-globally-managed-devices.conf"
		for s in systemd-networkd systemd-networkd-wait-online; do
			! has_unit $s || inside systemctl disable $s.service 2>/dev/null || true
		done
		target=graphical; [ "$DESK" != none ] || target=multi-user
		ln -sf "/usr/lib/systemd/system/$target.target" "$R/etc/systemd/system/default.target"
	fi
	if [ "$SSH" = yes ]; then enable sshd ssh
	elif [ "$DISTRO" != alpine ]; then inside systemctl disable ssh.service ssh.socket sshd.service 2>/dev/null || true
	fi
	desktop_keyboard
	[ -z "$LOGIN" ] || login_screen
}

desktop_keyboard() {
	case $DESK in
	xfce | lxqt | mate | cinnamon)
		kb=onboard; [ -e "$R/usr/bin/onboard" ] || kb=florence
		[ -e "$R/usr/bin/$kb" ] || { echo "WARNING: no touch keyboard was installed."; return; }
		mkdir -p "$R/etc/xdg/autostart"
		cat > "$R/etc/xdg/autostart/t585-keyboard.desktop" <<-EOF
		[Desktop Entry]
		Type=Application
		Name=Touch keyboard
		Exec=$kb
		EOF
		;;
	plasma | plamo)
		for f in org.kde.plasma.keyboard com.github.maliit.keyboard; do
			[ -e "$R/usr/share/applications/$f.desktop" ] || continue
			mkdir -p "$R/etc/xdg"
			! grep -q '^InputMethod' "$R/etc/xdg/kwinrc" 2>/dev/null || return 0
			printf '\n[Wayland]\nInputMethod=/usr/share/applications/%s.desktop\nVirtualKeyboardEnabled=true\n' \
				"$f" >> "$R/etc/xdg/kwinrc"
			return
		done
		echo "WARNING: no touch keyboard was installed." ;;
	esac
}

# A language that cannot be made is no reason to stop: then it stays English.
set_language() {
	lang=${LOCALE%_*} font=
	[ "$(field languages.txt 4 "$LOCALE")" != cjk ] || font=cjk
	case $(link 6) in
	apt | pacman)
		touch "$R/etc/locale.gen"
		sed -i "s/^# *\($LOCALE\.UTF-8 UTF-8\)/\1/" "$R/etc/locale.gen"
		grep -q "^$LOCALE\.UTF-8 " "$R/etc/locale.gen" || echo "$LOCALE.UTF-8 UTF-8" >> "$R/etc/locale.gen"
		inside locale-gen || true
		if [ "$DISTRO" = ubuntu ] && [ "$lang" != en ]; then
			[ "$LOCALE" != zh_CN ] || lang=zh-hans
			pm_install "language-pack-$lang" "language-pack-gnome-$lang" || true
		fi
		[ -z "$font" ] || { [ "$(link 6)" = apt ] && font=fonts-noto-cjk || font=noto-fonts-cjk; } ;;
	dnf)
		pm_install "glibc-langpack-$lang" "langpacks-$lang" || pm_install "glibc-langpack-$lang" || true
		[ -z "$font" ] || font=google-noto-sans-cjk-fonts ;;
	apk)
		[ "$lang" = en ] || pm_install musl-locales lang || true
		[ -z "$font" ] || font=font-noto-cjk ;;
	esac
	[ -z "$font" ] || pm_install "$font" || echo "WARNING: $font was not installed, some letters may be missing."
	l=$LOCALE.UTF-8
	if [ "$DISTRO" != alpine ] && ! inside locale -a | grep -qi "^$LOCALE\.utf-*8\$"; then
		echo "WARNING: no language $LOCALE in $(link 2). It stays English."
		l=C.UTF-8
	fi
	echo "LANG=$l" > "$R/etc/locale.conf"
	[ "$(link 6)" != apt ] || { mkdir -p "$R/etc/default"; echo "LANG=$l" > "$R/etc/default/locale"; }
	[ "$DISTRO" != alpine ] || echo "export LANG=$l" > "$R/etc/profile.d/t585-language.sh"
	echo "Language: $l"
}

set_keys() {
	change=; case $KEYS in *,*) change=grp:alt_shift_toggle ;; esac
	mkdir -p "$R/etc/X11/xorg.conf.d" "$R/etc/default" "$R/etc/xdg"
	cat > "$R/etc/X11/xorg.conf.d/00-keyboard.conf" <<-EOF
	Section "InputClass"
	        Identifier "system-keyboard"
	        MatchIsKeyboard "on"
	        Option "XkbLayout" "$KEYS"
	        Option "XkbOptions" "$change"
	EndSection
	EOF
	[ "$(link 6)" != apt ] || printf 'XKBMODEL="pc105"\nXKBLAYOUT="%s"\nXKBVARIANT=""\nXKBOPTIONS="%s"\nBACKSPACE="guess"\n' \
		"$KEYS" "$change" > "$R/etc/default/keyboard"
	case $DESK in
	plasma | plamo)
		printf '[Layout]\nLayoutList=%s\nOptions=%s\nResetOldOptions=true\nUse=true\n' "$KEYS" "$change" \
			> "$R/etc/xdg/kxkbrc" ;;
	esac
	# GNOME and Phosh, also for their touch keyboards
	s=$R/usr/share/glib-2.0/schemas
	[ -e "$s/org.gnome.desktop.input-sources.gschema.xml" ] ||
		[ -e "$s/org.gnome.desktop.enums.xml" ] || return 0
	printf "[org.gnome.desktop.input-sources]\nsources=[%s]\n" \
		"$(echo "$KEYS" | sed "s/\([a-z][a-z]*\)/('xkb','\1')/g")" > "$s/91_t585-keyboard.gschema.override"
	inside glib-compile-schemas /usr/share/glib-2.0/schemas ||
		echo "WARNING: the keyboard layout was not set for GNOME and Phosh."
}

# The system is complete without these, so a bad one does not stop the installation.
step_extra() {
	rm -f "$T/extra.failed"
	[ -n "$EXTRA" ] || { echo "None chosen."; return; }
	no_services
	pm_install $EXTRA && return
	echo "Not all together. Trying one after the other."
	for x in $EXTRA; do
		pm_install "$x" && continue
		echo "$x" >> "$T/extra.failed"
		[ "$(link 6)" != apt ] || { inside dpkg --configure -a; inside apt-get -y -f install; } || true
	done
	[ ! -s "$T/extra.failed" ] || echo "WARNING: not installed: $(tr '\n' ' ' < "$T/extra.failed")"
}

step_modem() {
	[ "$MODEM" = yes ] || { echo "Not wanted."; return; }
	nv=$L/modem/nv_data.bin
	if [ ! -s "$nv" ]; then
		mkdir -p "$L/modem" "$T/efs"; chmod 700 "$L/modem"
		efs=
		for p in /sys/class/block/mmcblk0p*; do
			grep -qx PARTNAME=EFS "$p/uevent" && efs=/dev/${p##*/}
		done
		[ -n "$efs" ] || die "No EFS partition found. Without the SIM: install.sh, then answer 10."
		mount -t ext4 -o ro,noload "$efs" "$T/efs"
		cp "$T/efs/nv_data.bin" "$nv.new" || { umount "$T/efs"; die "No modem settings in EFS."; }
		umount "$T/efs"; rmdir "$T/efs"
		[ "$(wc -c < "$nv.new")" -eq 1048576 ] || { rm -f "$nv.new"; die "The modem settings in EFS look damaged."; }
		chmod 600 "$nv.new"; mv "$nv.new" "$nv"
	fi
	mkdir -p "$R/var/lib/t585-modem"
	cp "$nv" "$R/var/lib/t585-modem/nv_data.bin"
	chown -R 0:0 "$R/var/lib/t585-modem"
	chmod 700 "$R/var/lib/t585-modem"; chmod 600 "$R/var/lib/t585-modem/nv_data.bin"
	enable t585-modem
	[ -e "$R/usr/libexec/mbim-proxy" ] || [ -n "$(find "$R/usr/lib" -name mbim-proxy 2>/dev/null)" ] ||
		echo "WARNING: mbim-proxy is missing, the SIM will not work."
	echo "Copied this tablet's modem settings."
}

step_finish() {
	case $(link 6) in
	apt) inside apt-get clean; rm -f "$R/usr/sbin/policy-rc.d" ;;
	pacman) rm -rf "$R"/var/cache/pacman/pkg/* ;;
	dnf) inside dnf clean all >/dev/null ;;
	esac
	[ "$DISTRO" = alpine ] || : > "$R/etc/machine-id"
	df -h "$R" | awk 'END { print "Used in the image: " $(NF - 3) " of " $(NF - 4) }'
	stop_inside
	sync
	for m in run dev/pts dev sys proc; do umount "$R/$m"; done
	umount "$R"
	mkdir -p "$H/work"; mount -o bind "$T" "$H/work"
	helper e2fsck -fp /work/new.img || [ $? -eq 1 ]
	umount "$H/work"
	mkdir -p "$L/images"
	[ ! -e "$L/images/$FILE.img" ] || die "$FILE.img appeared meanwhile. Rename it, then: continue"
	mv "$IMG" "$L/images/$FILE.img"
	sync
}

run_steps() {
	all=$(echo $STEPS | wc -w); n=0
	for s in $STEPS; do
		n=$((n + 1))
		grep -qx "$s" "$T/done" 2>/dev/null && continue
		say "$n/$all  $(title "$s")"
		{ ( set -e; mount_all; "step_$s" ); echo $? > "$T/rc"; } 2>&1 | tee -a "$T/install.log"
		if [ "$(cat "$T/rc")" != 0 ]; then
			cat <<EOF

It stopped at step $n: $(title "$s"). The reason is above.

  cd $I
  sh install.sh continue    try this step again
  sh install.sh enter       a shell in the new system
  sh install.sh clean       forget it, free the space

All that was written:
  nano $T/install.log
EOF
			return 1
		fi
		echo "$s" >> "$T/done"
	done
}
title() {
	case $1 in
	check) echo "Space, battery, modules" ;; net) echo "Wi-Fi and time" ;;
	helper) echo "Tools for the installation" ;; image) echo "Empty image" ;;
	base) echo "Download $(link 2)" ;; ours) echo "Drivers of the tablet" ;;
	packages) echo "Updates and basic programs" ;;
	desktop) echo "$(name_of desktop "$DESK")" ;; mesa) echo "Patched Mesa" ;;
	swap) echo "Swap" ;; user) echo "User and settings" ;;
	modem) echo "SIM and modem" ;; extra) echo "More packages" ;; finish) echo "Check and finish" ;;
	esac
}

clean() {
	umount_all || die "Something in $T is still in use. Restart the tablet, then clean again."
	! mounted "$T/efs" || umount "$T/efs" || die "EFS is still mounted."
	! mounted "$T/android" || umount "$T/android" || die "Android's system is still mounted."
	rm -rf "$H"
	rm -f "$IMG" "$T/formatted" "$T/answers" "$T/done" "$T/rc" "$T/helper.tar.gz" \
		"$T"/packages.* "$T/list" "$T/list.packed" "$T/found" "$T/extra.failed"
}

[ "$(id -u)" = 0 ] || [ -n "$T585_TEST" ] || die "Run it as root."
case $1 in
continue | enter)
	[ -s "$T/answers" ] || die "There is nothing to continue."
	LOCALE=en_US; KEYS=us; HOST=; EXTRA=
	. "$T/answers"; WIFI_NEW=
	online || WIFI_NEW=1
	mount_all
	if [ "$1" = enter ]; then
		mounted "$R" || die "The new system is not there yet."
		echo "You are in the new system. Leave with: exit"
		inside /bin/sh -i; exit
	fi ;;
clean)	clean && rm -f "$T/install.log" && echo "Gone."; exit ;;
'')
	if [ -s "$T/answers" ]; then
		echo "An installation is not finished: $(sed -n "s/^FILE='\(.*\)'/\1/p" "$T/answers")"
		printf 'c = continue it, n = new one, other = leave: '; read -r a
		case $a in c) exec sh "$0" continue ;; n) ;; *) exit 0 ;; esac
	fi
	ask_all
	mkdir -p "$T"; clean; rm -f "$T/install.log"
	save_answers ;;
*)	cat <<'EOF'
install.sh             ask, then install
install.sh continue    go on after an error, from the step that failed
install.sh enter       a shell inside the new, unfinished system
install.sh clean       forget it and give the space back
EOF
	exit 2 ;;
esac

run_steps
[ $? -eq 0 ] || exit 1
failed=$(tr '\n' ' ' < "$T/extra.failed" 2>/dev/null)
clean
say "$(name_of distro "$DISTRO") is ready"
echo
echo "It is in the boot menu as $FILE. Restart: reboot"
[ -z "$failed" ] || echo "These packages could not be installed: $failed"
