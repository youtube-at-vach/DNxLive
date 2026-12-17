"""Local RTMPS check. Generate a short-lived CA in a private directory, never installed."""
import socket, ssl, subprocess, tempfile, time, select
from contextlib import closing
from pathlib import Path

def large_fixture(path):
    # Add one HEVC filler NAL to each synthetic picture. This exercises
    # multiple AVIO blocks, TLS records and RTMP chunks per FLV tag.
    data=Path(".build/synthetic.flv").read_bytes()
    i=13
    n=93750
    filler=n.to_bytes(4,"big")+b"\x4c\x01"+b"\xff"*(n-3)+b"\x80"
    pictures=0
    with open(path,"wb") as out:
        out.write(data[:i])
        while i<len(data):
            header=data[i:i+11]
            size=int.from_bytes(header[1:4],"big")
            body=data[i+11:i+11+size]
            if header[0]==9 and (body[0]&15) in (1,3):
                body+=filler
                pictures+=1
            out.write(header[:1]+len(body).to_bytes(3,"big")+header[4:]+body+(len(body)+11).to_bytes(4,"big"))
            i+=size+15
    assert i==len(data) and pictures==444

def listener():
    sock=socket.socket()
    sock.bind(("127.0.0.1",0))
    sock.listen()
    sock.settimeout(8)
    return sock

with tempfile.TemporaryDirectory() as tmp, closing(listener()) as server:
    fixture=tmp+"/large.flv"
    large_fixture(fixture)
    ca=tmp+"/cert.pem"
    secret=tmp+"/secret.pem"
    subprocess.run(["openssl","req","-x509","-newkey","rsa:2048","-nodes","-keyout",secret,
        "-out",ca,"-days","1","-subj","/CN=localhost","-addext","subjectAltName=IP:127.0.0.1",
        "-addext","extendedKeyUsage=serverAuth"],check=True,stderr=subprocess.DEVNULL)
    ctx=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(ca,secret)
    with closing(listener()) as reserve:
        port=reserve.getsockname()[1]
    recv=subprocess.Popen([".build/ffmpeg-8.1.4/ffprobe","-v","error","-f","flv","-listen","1",
        "-rw_timeout","2500000","-timeout","8","-show_packets","-show_entries","packet=stream_index,dts","-of","csv=p=0",
        "-i",f"rtmp://127.0.0.1:{port}/live2/local-test"],stdout=subprocess.PIPE)
    time.sleep(.5)
    send=subprocess.Popen([".build/transport",str(server.getsockname()[1]),ca,fixture])
    try:
        with closing(socket.create_connection(("127.0.0.1",port))) as plain, ctx.wrap_socket(server.accept()[0],server_side=True) as tls:
            body=bytearray()
            while True:
                readers=[tls] if tls.pending() else select.select([tls,plain],[],[],5)[0]
                if not readers: raise RuntimeError("timeout")
                if tls in readers:
                    try: b=tls.recv(65536)
                    except ConnectionResetError:
                        # An unread RTMP acknowledgement can cause a reset on
                        # close. Still require sender success and every packet.
                        break
                    if not b: break
                    if len(body)<16384: body.extend(b)
                    plain.sendall(b)
                if plain in readers:
                    b=plain.recv(4096)
                    if not b: break
                    tls.sendall(b)
        assert send.wait(timeout=5)==0
        text=recv.communicate(timeout=7)[0].decode()
        assert recv.returncode==0
        for index,expected in [(0,444),(1,878)]:
            times=[int(row.split(",")[1]) for row in text.splitlines() if row.startswith(str(index)+",")]
            assert len(times)==expected, (index,len(times))
            assert all(a<b for a,b in zip(times,times[1:])), "non-monotonic DTS"
            if index==1: assert max(b-a for a,b in zip(times,times[1:]))<=24, "audio discontinuity"
            if index==0: assert 5400 < max(b-a for a,b in zip(times,times[1:])) < 5500
            assert times[0]==0 and 20300 <= times[-1] <= 20450, (index,times[0],times[-1])
        assert b"hvc1" in body and b"fourCcList" in body and b"local-test" in body
        print("PASS: TLS / RTMP publish / HEVC advertisement / 444 HEVC + 878 AAC packets / monotonic DTS")
    finally:
        for p in (recv,send):
            if p.poll() is None: p.kill()
            p.wait()
