echo hi
x=sub; echo "$x"
for i in 1 2; do echo $i; done
f() { return 3; }; f; echo "rc=$?"
cd /tmp && pwd
[[ -d /tmp ]] && echo dir
read -t 0.1 v </dev/null
trap 'echo trapped' INT; kill -INT $$
