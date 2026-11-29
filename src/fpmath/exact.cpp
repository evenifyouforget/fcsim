// Exact decimal <-> double conversion for exact save/load mode (#59).
//
// fp_strtod emulates Flash's number parser, which is not correctly rounded, so
// a double written as decimal text does not always read back as itself. These
// two functions are correctly rounded (round half to even), and
// fp_dtostr_exact writes the shortest decimal that fp_strtod_exact reads back
// as the same double. Everything is done with integers: no libc, no long
// double.

#include <fpmath/fpmath.h>
#include <stdint.h>

extern "C" {
int fp_exact_load = 0;
int fp_exact_save = 0;
}

namespace {

const int BIG_WORDS = 200; // 6400 bits; enough for 400 digits and 10^330

struct big {
  uint32_t w[BIG_WORDS];
  int n;
  bool ovf;
};

void big_set(big &b, uint64_t v) {
  b.n = 0;
  b.ovf = false;
  while (v) {
    b.w[b.n++] = (uint32_t)v;
    v >>= 32;
  }
}

void big_mul(big &b, uint32_t m) {
  uint64_t carry = 0;
  for (int i = 0; i < b.n; i++) {
    uint64_t t = (uint64_t)b.w[i] * m + carry;
    b.w[i] = (uint32_t)t;
    carry = t >> 32;
  }
  if (carry) {
    if (b.n >= BIG_WORDS) {
      b.ovf = true;
      return;
    }
    b.w[b.n++] = (uint32_t)carry;
  }
}

void big_add(big &b, uint32_t a) {
  uint64_t carry = a;
  for (int i = 0; carry && i < b.n; i++) {
    uint64_t t = (uint64_t)b.w[i] + carry;
    b.w[i] = (uint32_t)t;
    carry = t >> 32;
  }
  if (carry) {
    if (b.n >= BIG_WORDS) {
      b.ovf = true;
      return;
    }
    b.w[b.n++] = (uint32_t)carry;
  }
}

void big_shl(big &b, int bits) {
  if (b.n == 0 || b.ovf)
    return;
  int words = bits / 32;
  int r = bits % 32;
  if (b.n + words + 1 > BIG_WORDS) {
    b.ovf = true;
    return;
  }
  if (r) {
    uint32_t carry = 0;
    for (int i = 0; i < b.n; i++) {
      uint32_t next = b.w[i] >> (32 - r);
      b.w[i] = (b.w[i] << r) | carry;
      carry = next;
    }
    if (carry)
      b.w[b.n++] = carry;
  }
  if (words) {
    for (int i = b.n - 1; i >= 0; i--)
      b.w[i + words] = b.w[i];
    for (int i = 0; i < words; i++)
      b.w[i] = 0;
    b.n += words;
  }
}

// multiply by base^k, base 10 or 5
void big_mul_pow(big &b, uint32_t base, int k) {
  uint32_t chunk = 1;
  int per = 0;
  for (uint32_t t = base; t <= 1000000000u / base; t *= base)
    per++; // largest power of base that fits below 10^9
  per++;
  chunk = 1;
  for (int i = 0; i < per; i++)
    chunk *= base;
  while (k >= per && !b.ovf) {
    big_mul(b, chunk);
    k -= per;
  }
  uint32_t rest = 1;
  for (int i = 0; i < k; i++)
    rest *= base;
  if (!b.ovf && k > 0)
    big_mul(b, rest);
}

int big_cmp(const big &a, const big &b) {
  if (a.n != b.n)
    return a.n < b.n ? -1 : 1;
  for (int i = a.n - 1; i >= 0; i--) {
    if (a.w[i] != b.w[i])
      return a.w[i] < b.w[i] ? -1 : 1;
  }
  return 0;
}

// sign of D * 10^E - M * 2^B; 2 if a number is too big to represent
int cmp_exact(const big &d, int e10, uint64_t m, int b2) {
  big l = d, r;
  big_set(r, m);
  if (e10 > 0)
    big_mul_pow(l, 10, e10);
  else if (e10 < 0)
    big_mul_pow(r, 10, -e10);
  if (b2 > 0)
    big_shl(r, b2);
  else if (b2 < 0)
    big_shl(l, -b2);
  if (l.ovf || r.ovf)
    return 2;
  return big_cmp(l, r);
}

double bits_to_double(uint64_t bits) {
  union {
    uint64_t u;
    double d;
  } v;
  v.u = bits;
  return v.d;
}

uint64_t double_to_bits(double d) {
  union {
    uint64_t u;
    double d;
  } v;
  v.d = d;
  return v.u;
}

double pow10_approx(int k) {
  double x = 10.0, res = 1.0;
  while (k) {
    if (k & 1)
      res *= x;
    x *= x;
    k >>= 1;
  }
  return res;
}

// decompose the bits of a finite non-negative double into m * 2^e
void decompose(uint64_t bits, uint64_t &m, int &e) {
  uint64_t frac = bits & ((1ull << 52) - 1);
  int ef = (int)(bits >> 52);
  if (ef == 0) {
    m = frac;
    e = -1074;
  } else {
    m = frac | (1ull << 52);
    e = ef - 1075;
  }
}

const uint64_t INF_BITS = 0x7FF0000000000000ull;

// The double nearest to digits * 10^e10 (digits: nd decimal digits, no
// leading zero, nonzero value). Returns false if it can't decide.
bool round_digits(const char *digits, int nd, int e10, double &out) {
  big d;
  big_set(d, 0);
  for (int i = 0; i < nd; i++) {
    big_mul(d, 10);
    big_add(d, (uint32_t)(digits[i] - '0'));
    if (d.ovf)
      return false;
  }
  // value is below 10^(nd+e10) and at least 10^(nd+e10-1)
  if (nd + e10 > 310) {
    out = bits_to_double(INF_BITS);
    return true;
  }
  if (nd + e10 < -330) {
    out = 0.0;
    return true;
  }

  // starting guess from the leading 18 digits, off by a few ulps at most
  int lead = nd < 18 ? nd : 18;
  uint64_t head = 0;
  for (int i = 0; i < lead; i++)
    head = head * 10 + (uint64_t)(digits[i] - '0');
  int ee = e10 + (nd - lead);
  double guess = (double)head;
  if (ee >= 0) {
    guess *= pow10_approx(ee);
  } else {
    int k = -ee;
    while (k > 300) {
      guess /= pow10_approx(300);
      k -= 300;
    }
    guess /= pow10_approx(k);
  }
  uint64_t bits = double_to_bits(guess);
  if (bits > INF_BITS)
    bits = INF_BITS;

  for (int step = 0; step < 64; step++) {
    if (bits >= INF_BITS) {
      // is the value at least halfway from the largest finite to "2^1024"?
      uint64_t m;
      int e;
      decompose(INF_BITS - 1, m, e);
      int c = cmp_exact(d, e10, 2 * m + 1, e - 1);
      if (c == 2)
        return false;
      if (c >= 0) {
        out = bits_to_double(INF_BITS);
        return true;
      }
      bits = INF_BITS - 1;
      continue;
    }
    uint64_t m;
    int e;
    decompose(bits, m, e);
    int up = cmp_exact(d, e10, 2 * m + 1, e - 1);
    if (up == 2)
      return false;
    if (up > 0 || (up == 0 && (m & 1))) {
      bits++;
      continue;
    }
    if (bits > 0) {
      uint64_t frac = bits & ((1ull << 52) - 1);
      int ef = (int)(bits >> 52);
      int low;
      if (frac == 0 && ef > 1)
        low = cmp_exact(d, e10, 4 * m - 1, e - 2);
      else
        low = cmp_exact(d, e10, 2 * m - 1, e - 1);
      if (low == 2)
        return false;
      if (low < 0 || (low == 0 && (m & 1))) {
        bits--;
        continue;
      }
    }
    out = bits_to_double(bits);
    return true;
  }
  return false;
}

} // namespace

extern "C" int fp_strtod_exact(const char *str, int len, double *res) {
  static const int MAX_DIGITS = 400;
  char digits[MAX_DIGITS];
  int nd = 0;
  bool neg = false;
  int after_point = 0; // digits seen after the decimal point
  bool seen_point = false;
  int dropped_zeros = 0; // zeros not yet stored (leading and trailing)
  long exp = 0;
  int i = 0;

  if (len > 0 && (str[0] == '-' || str[0] == '+')) {
    neg = str[0] == '-';
    i = 1;
  }
  for (; i < len; i++) {
    char c = str[i];
    if (c >= '0' && c <= '9') {
      if (seen_point)
        after_point++;
      if (c == '0') {
        if (nd > 0)
          dropped_zeros++; // only stored if a nonzero digit follows
      } else {
        if (nd + dropped_zeros + 1 > MAX_DIGITS)
          return -1;
        for (; dropped_zeros > 0; dropped_zeros--)
          digits[nd++] = '0';
        digits[nd++] = c;
      }
    } else if (c == '.') {
      seen_point = true;
    } else if (c == 'e' || c == 'E') {
      bool eneg = false;
      int j = i + 1;
      if (j < len && (str[j] == '-' || str[j] == '+')) {
        eneg = str[j] == '-';
        j++;
      }
      for (; j < len && str[j] >= '0' && str[j] <= '9'; j++) {
        if (exp < 100000)
          exp = exp * 10 + (str[j] - '0');
      }
      if (eneg)
        exp = -exp;
      break;
    }
  }

  // trailing zeros of the digit string were never stored: they are part of
  // the exponent
  long e10 = exp - after_point + dropped_zeros;
  double value = 0.0;
  if (nd > 0) {
    if (!round_digits(digits, nd, (int)e10, value))
      return -1;
  }
  *res = neg ? -value : value;
  return 0;
}

namespace {

// digits of the exact value of a finite positive double: v = S * 10^q
// returns the digit count (S has no trailing zeros)
int exact_digits(double v, char *s, int cap, int &q) {
  uint64_t m;
  int e;
  decompose(double_to_bits(v), m, e);
  big b;
  big_set(b, m);
  q = 0;
  if (e >= 0)
    big_shl(b, e);
  else {
    big_mul_pow(b, 5, -e);
    q = e;
  }
  if (b.ovf)
    return 0;
  // repeated division by 10^9, least significant chunk first
  char rev[BIG_WORDS * 10 + 16];
  int n = 0;
  while (b.n > 0) {
    uint64_t rem = 0;
    for (int i = b.n - 1; i >= 0; i--) {
      uint64_t cur = (rem << 32) | b.w[i];
      b.w[i] = (uint32_t)(cur / 1000000000u);
      rem = cur % 1000000000u;
    }
    while (b.n > 0 && b.w[b.n - 1] == 0)
      b.n--;
    for (int k = 0; k < 9; k++) {
      rev[n++] = (char)('0' + rem % 10);
      rem /= 10;
    }
  }
  while (n > 0 && rev[n - 1] == '0')
    n--; // leading zeros of the number
  int lo = 0;
  while (lo < n && rev[lo] == '0') {
    lo++;
    q++; // trailing zeros move into the exponent
  }
  int count = n - lo;
  if (count > cap)
    return 0;
  for (int i = 0; i < count; i++)
    s[i] = rev[n - 1 - i];
  return count;
}

// writes the p-digit rounding of s (n digits) into out, returns the new
// decimal exponent adjustment (1 if the rounding carried into a new digit)
int round_to(const char *s, int n, int p, char *out) {
  for (int i = 0; i < p; i++)
    out[i] = s[i];
  if (p >= n)
    return 0;
  bool up;
  if (s[p] > '5')
    up = true;
  else if (s[p] < '5')
    up = false;
  else {
    bool more = false;
    for (int i = p + 1; i < n; i++)
      if (s[i] != '0')
        more = true;
    up = more || ((out[p - 1] - '0') & 1);
  }
  if (!up)
    return 0;
  int i = p - 1;
  while (i >= 0 && out[i] == '9') {
    out[i] = '0';
    i--;
  }
  if (i >= 0) {
    out[i]++;
    return 0;
  }
  out[0] = '1';
  for (int k = 1; k < p; k++)
    out[k] = '0';
  return 1;
}

// formats digits c (p digits, value 0.c * 10^x) as text
int format_digits(char *buf, const char *c, int p, int x) {
  while (p > 1 && c[p - 1] == '0')
    p--;
  char *o = buf;
  if (x > 0 && x <= 21) {
    for (int i = 0; i < x; i++)
      *o++ = i < p ? c[i] : '0';
    if (p > x) {
      *o++ = '.';
      for (int i = x; i < p; i++)
        *o++ = c[i];
    }
  } else if (x <= 0 && x > -7) {
    *o++ = '0';
    *o++ = '.';
    for (int i = 0; i < -x; i++)
      *o++ = '0';
    for (int i = 0; i < p; i++)
      *o++ = c[i];
  } else {
    *o++ = c[0];
    if (p > 1) {
      *o++ = '.';
      for (int i = 1; i < p; i++)
        *o++ = c[i];
    }
    *o++ = 'e';
    int ex = x - 1;
    if (ex < 0) {
      *o++ = '-';
      ex = -ex;
    }
    char tmp[8];
    int t = 0;
    do {
      tmp[t++] = (char)('0' + ex % 10);
      ex /= 10;
    } while (ex);
    while (t)
      *o++ = tmp[--t];
  }
  *o = 0;
  return (int)(o - buf);
}

} // namespace

extern "C" int fp_dtostr_exact(char *buf, double v) {
  uint64_t bits = double_to_bits(v);
  char *o = buf;
  if (bits >> 63)
    *o++ = '-';
  uint64_t mag = bits & ~(1ull << 63);
  if (mag == 0) {
    *o++ = '0';
    *o = 0;
    return (int)(o - buf);
  }
  if (mag >= INF_BITS) { // not a finite number; nothing sensible to write
    *o++ = '0';
    *o = 0;
    return (int)(o - buf);
  }
  double a = bits_to_double(mag);

  char s[800];
  int q;
  int n = exact_digits(a, s, (int)sizeof s, q);
  if (n == 0) {
    *o++ = '0';
    *o = 0;
    return (int)(o - buf);
  }
  int x0 = n + q; // a = 0.s * 10^x0

  // the smallest digit count that reads back as the same double
  int lo = 1, hi = n < 17 ? n : 17;
  while (lo < hi) {
    int mid = (lo + hi) / 2;
    char c[20], text[64];
    int carry = round_to(s, n, mid, c);
    int text_len = format_digits(text, c, mid, x0 + carry);
    double back;
    if (fp_strtod_exact(text, text_len, &back) == 0 &&
        double_to_bits(back) == mag)
      hi = mid;
    else
      lo = mid + 1;
  }
  char c[20];
  int carry = round_to(s, n, lo, c);
  o += format_digits(o, c, lo, x0 + carry);
  return (int)(o - buf);
}
