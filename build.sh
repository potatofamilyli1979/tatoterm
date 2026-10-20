proxychains cmake -DTATOTERM_RELEASE_PUBKEY=3Ha9KJ3RYVx0a01k9feWC4CtUZfY8lIwL41t5XzhMPI= -DCMAKE_BUILD_TYPE=Release -S . -B build
cmake --build build -j8
cd build
cpack -G DEB
cd -
curversion=$(cat CMakeLists.txt |grep 'project(tatoterm VERSION' |awk '{print $3}')
filename="tatoterm_${curversion}_amd64.deb"
./packaging/release/sign-release.py sign --version $curversion ./build/$filename
