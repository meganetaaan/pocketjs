import TCP from "./tcp.js";

export default class TLS extends TCP {
  constructor(options) {
    const tls = options.tls;
    if (!tls || typeof tls.host !== "string" || !tls.host || tls.host.includes("\0"))
      throw TypeError("TLS hostname required");
    if (Object.keys(tls).some(k => !["host","verify","minimumVersion","maximumVersion"].includes(k)) ||
        (tls.verify !== undefined && tls.verify !== true) ||
        (tls.minimumVersion !== undefined && tls.minimumVersion !== "TLSv1.2") ||
        (tls.maximumVersion !== undefined && tls.maximumVersion !== "TLSv1.2"))
      throw RangeError("verified TLS 1.2 only");
    super(options, tls.host);
  }
}
