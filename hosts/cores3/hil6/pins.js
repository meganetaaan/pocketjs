import Digital from "embedded:io/digital";
import Serial from "embedded:io/serial";

// One write per two UI turns. The ordinary pollPins owner drains ISR flags.
// G2 is always the input. UART uses the physical matrix, never internal echo.
export function pins(start, finish) {
  let tx, rx, uart, state=0, frame=0, level=0, events=0, expected=0;
  let mask=0, transitions=0, fault=0, completed=false, received=0, sentAt;
  const m={rise:0,fall:0,both:0,stale:0,uart:0,bytes:0,idle:0,error:0};
  const data=new Uint8Array(64);
  function close() {
    for (const handle of [rx,tx,uart]) {
      try { handle?.close(); } catch { fault=9; }
    }
    tx=rx=uart=undefined;
  }
  function done(error) {
    close();
    m.idle=Number(globalThis.__pinsIdle());
    m.error=fault || error || (m.idle ? 0 : 9);
    completed=true;
    finish(!m.error,m);
  }
  function listen(edge) {
    const current = new Digital({pin:2,mode:Digital.Input,edge,onReadable(){
      try {
        if (this!==rx || this!==current) { m.stale++; fault=6; return; }
        if (this.read()!==level) fault=4;
        events++;
      } catch { fault=4; }
    }});
    rx=current;
  }
  function openSerial(baud) {
    for(let i=0;i<data.length;i++) data[i]=(i*73 + m.uart*113)&255;
    received=0;
    uart=new Serial({port:2,transmit:1,receive:2,baud,onReadable(count){
      try {
        if (this!==uart || !sentAt || count>data.length-received) {fault=7; return;}
        const bytes=new Uint8Array(this.read(count));
        if (bytes.length!==count) fault=7;
        for (const b of bytes) if (b!==data[received++]) fault=7;
      } catch {fault=7;}
    }});
  }
  return (now,cancel)=>{
    if(completed) return;
    if(cancel || now-start>6500 || fault) return done(fault || (cancel?1:2));
    try {
      switch(state) {
        case 0:
          if(!globalThis.__pinsIdle()) return done(3);
          tx=new Digital({pin:1,mode:Digital.Output,initialValue:0});
          state=1; break;
        case 1:
          listen(++mask);
          transitions=events=expected=0;
          state=2; break;
        case 2:
          if (rx.read()!==level || events!==expected) return done(4);
          level^=1;
          tx.write(level);
          if (mask & (level?1:2)) expected++;
          state=3; break;
        case 3:
          // Poll runs after this step, once per frame.
          state=4; break;
        case 4:
          if(rx.read()!==level || events!==expected) return done(5);
          if(++transitions<8) {state=2;break;}
          if(mask===1) m.rise=events;
          if(mask===2) m.fall=events;
          if(mask===3) m.both=events;
          rx.close(); rx=undefined;
          if(mask<3) {state=1;break;}
          tx.close(); tx=undefined;
          state=5; break;
        case 5:
          if(!globalThis.__pinsIdle()) return done(9);
          sentAt=0;
          openSerial(m.uart?9600:115200);
          state=6; break;
        case 6:
          uart.write(data);
          sentAt=now;
          state=7; break;
        case 7:
          if(received!==data.length) {
            if(now-sentAt>900) return done(8);
            break;
          }
          frame=0; state=8; break;
        case 8:
          if(++frame<2) break;
          uart.close(); uart=undefined;
          m.bytes+=received;
          if(++m.uart===2) return done(0);
          state=5; break;
      }
    } catch { done(10+state); }
  };
}
