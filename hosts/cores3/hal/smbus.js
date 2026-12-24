import I2C from 'embedded:io/i2c'

function byte(value) {
  if (!Number.isInteger(value) || value < 0 || value > 255)
    throw new RangeError('invalid byte')
  return value
}

export default class SMBus extends I2C {
  #stop
  #closed = false

  constructor(options) {
    const {stop = false} = options
    if (typeof stop !== 'boolean') throw new TypeError('invalid stop')
    super(options)
    this.#stop = stop
  }

  close() {
    super.close()
    this.#closed = true
  }

  readUint8(register) {
    return new Uint8Array(this.readBuffer(register, 1))[0]
  }

  readUint16(register, bigEndian = false) {
    return new DataView(this.readBuffer(register, 2)).getUint16(0, !bigEndian)
  }

  readBuffer(register, destination) {
    if (this.#closed) throw new TypeError('closed SMBus')
    return this.writeRead(Uint8Array.of(byte(register)), destination, this.#stop)
  }

  writeUint8(register, value) {
    this.write(Uint8Array.of(byte(register), byte(value)))
  }

  writeUint16(register, value, bigEndian = false) {
    if (!Number.isInteger(value) || value < 0 || value > 65535)
      throw new RangeError('invalid word')
    const data = new Uint8Array(3)
    data[0] = byte(register)
    new DataView(data.buffer).setUint16(1, value, !bigEndian)
    this.write(data)
  }

  writeBuffer(register, buffer) {
    if (buffer instanceof ArrayBuffer) buffer = new Uint8Array(buffer)
    if (!ArrayBuffer.isView(buffer) || buffer.BYTES_PER_ELEMENT > 1)
      throw new TypeError('expected byte buffer')
    if (!buffer.byteLength || buffer.byteLength > 6) throw new RangeError('invalid payload')
    const data = new Uint8Array(1 + buffer.byteLength)
    data[0] = byte(register)
    data.set(new Uint8Array(buffer.buffer, buffer.byteOffset, buffer.byteLength), 1)
    this.write(data)
  }

  sendByte(command) { this.write(Uint8Array.of(byte(command))) }
  receiveByte() { return new Uint8Array(this.read(1))[0] }
}
