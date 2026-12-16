// Fine normal stores bank distance. XOR cancels it out of the parent nibbles.
uint scarMask(uint fine, uint parent) {
    uint bits = fine ^ parent;
    return (bits & 15u) | ((bits >> 12) & 240u);
}
