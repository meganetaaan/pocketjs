function bytes(value) {
  if (value instanceof ArrayBuffer) return new Uint8Array(value)
  if (!ArrayBuffer.isView(value) || value.BYTES_PER_ELEMENT > 1)
    throw new TypeError('expected byte buffer')
  return new Uint8Array(value.buffer, value.byteOffset, value.byteLength)
}

export default class I2C {
  #device

  constructor(options) {
    const {data, clock, port = 1, address, hz, format = 'buffer', target, timeout = 30} = options
    if (data !== 12 || clock !== 11 || port !== 1) throw new RangeError('K151 internal bus only')
    if (format !== 'buffer') throw new RangeError('invalid I2C format')
    if (target !== undefined) this.target = target
    this.#device = globalThis.__bus(address, hz, timeout)
  }

  close() {
    this.#device?.()
    this.#device = undefined
  }

  get format() { return 'buffer' }
  set format(value) {
    if (value !== 'buffer') throw new RangeError('invalid I2C format')
  }

  #transfer(source, destination, stop) {
    if (!this.#device) throw new SyntaxError('closed I2C')
    if (typeof stop !== 'boolean') throw new TypeError('invalid stop')
    let tx = null
    if (source !== null) {
      const view = bytes(source)
      if (!view.length || view.length > 7) throw new RangeError('invalid write length')
      tx = view.slice().buffer
    }
    if (destination === null) return this.#device(tx, 0)
    const allocate = typeof destination === 'number'
    const out = allocate ? undefined : bytes(destination)
    const size = allocate ? destination : out.length
    if (!Number.isInteger(size) || size < 1 || size > 32) throw new RangeError('invalid read length')
    if (tx && stop) {
      if (tx.byteLength !== 1) throw new RangeError('expected one selector')
      this.#device(tx, 0)
      tx = null
    }
    const result = this.#device(tx, size)
    if (allocate) return result
    out.set(new Uint8Array(result))
    return size
  }

  read(destination, stop = true) {
    if (destination === null) throw new TypeError('missing destination')
    if (!stop) throw new RangeError('cannot hold shared bus')
    return this.#transfer(null, destination, stop)
  }

  write(source, stop = true) {
    if (source === null) throw new TypeError('missing source')
    if (!stop) throw new RangeError('use writeRead for repeated START')
    return this.#transfer(source, null, stop)
  }

  writeRead(source, destination, stop = false) {
    if (source === null || destination === null) throw new TypeError('missing buffer')
    return this.#transfer(source, destination, stop)
  }
}
