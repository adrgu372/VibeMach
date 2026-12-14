import pathlib,struct,sys
out=pathlib.Path(sys.argv[1]); entries=[]
for arg in sys.argv[2:]:
    name,filename=arg.split('=',1); data=pathlib.Path(filename).read_bytes(); path=name.encode('ascii')
    assert len(path)<64 and path.startswith(b'/')
    entries.append(path.ljust(64,b'\0')+struct.pack('<II',len(data),0)+data+b'\0'*((-len(data))%8))
out.write_bytes(b'VRF1'+struct.pack('<I',len(entries))+b''.join(entries))
