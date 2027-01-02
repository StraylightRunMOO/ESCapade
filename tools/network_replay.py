"""Deterministic real-socket TELNET fixture, fragmented at every byte boundary."""
import pathlib,socket,subprocess,sys,threading,time
binary=sys.argv[1]; output=pathlib.Path(sys.argv[2])
fixture=b'\xff\xfb\x01\xff\xfd\x1fHello\r\n\x1b[31mred\x1b[0m\xff\xff!\r\n'
expected=b'Hello\r\n\x1b[31mred\x1b[0m\xff!\r\n'
received=[]
with socket.socket() as server:
 server.bind(('127.0.0.1',0));server.listen();server.settimeout(12)
 def peer():
  try:
   conn,_=server.accept()
   with conn:
    conn.settimeout(.2)
    for byte in fixture:conn.sendall(bytes([byte]));time.sleep(.001)
    for _ in range(10):
     try:received.append(conn.recv(8192))
     except TimeoutError:break
    conn.shutdown(socket.SHUT_WR)
  except TimeoutError:pass
 worker=threading.Thread(target=peer,daemon=True);worker.start()
 result=subprocess.run([binary,f'tcp://127.0.0.1:{server.getsockname()[1]}',str(output)],timeout=15)
 if result.returncode==77:
  print('FAIL: backend unavailable');sys.exit(77)
 worker.join(timeout=2)
 if result.returncode:sys.exit(result.returncode)
 assert output.read_bytes()==expected,(output.read_bytes(),expected)
 wire = b''.join(received)
 assert b'A\xff\xffB' in wire, received
 assert b'\xff\xfb\x1f' in wire, received
 assert b'\xff\xfa\x1f\x00\x50\x00\x18\xff\xf0' in wire, received
 print('PASS: fragmented TELNET bytes, IAC escaping, EOF and joined teardown')

