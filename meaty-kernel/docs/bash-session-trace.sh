echo hi
ls /etc | wc -l
x=$(echo sub); echo "$x"
cat /etc/hostname | tr a-z A-Z >/dev/null
for i in 1 2; do echo $i; done
f() { return 3; }; f; echo "rc=$?"
[[ -d /tmp ]] && echo dir
cd /tmp && pwd
read -t 0.1 v </dev/null; echo "read rc=$?"
sleep 0 & wait $!
trap 'echo trapped' INT; kill -INT $$ 2>/dev/null
