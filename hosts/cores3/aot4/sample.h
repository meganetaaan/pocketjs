// Generated from Stack-chan Si12T.sample(), source SHA-256 9d62d882c9b4ad2ae18454d1a2fa79c2bfae7d32519dcc3c8cdb51a88a6f2077
typedef struct { unsigned ch0, ch1, ch2; } si12t_sample;
static si12t_sample decode_si12t(unsigned value) {
    const unsigned bits = value & 0x3f;
    return (si12t_sample){bits & 3, (bits >> 2) & 3, bits >> 4};
}
