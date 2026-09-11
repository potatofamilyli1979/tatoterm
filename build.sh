proxychains cmake -DTATOTERM_RELEASE_PUBKEY=3Ha9KJ3RYVx0a01k9feWC4CtUZfY8lIwL41t5XzhMPI= -S . -B build
cmake --build build -j8
cd build
cpack -G DEB
cd -
echo ./packaging/release/sign-release.py sign --version 0.5.2 ./build/tatoterm_0.5.2_amd64.deb
