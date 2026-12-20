"""Isolated QA TCP relay: forward unchanged; retain only action headers,
movement/cast/item-use/recovery payloads, and selected server gameplay packets, never login payloads.
No dependency on GameDB and no changes to the GameServer or bot binary.
Framing is independently checked against ktmcore serialization/framing.cpp;
client XOR 0x8c is the existing isolated AsyncPeer transport setting.
"""
import argparse
import asyncio
import json
from pathlib import Path
import struct
import time
import zlib


# Reviewed against ktmcore session/outgoing.cpp, pulse.cpp and entry.cpp:
# movement route, position report, empty map-ready, ordinary item-use (160:
# own role and bag DB IDs), stop and skill cast. CS_SprUseGoods.cs agrees.
# 50008 is numeric direction/position/action/start tick; 50011 is the numeric
# revive method. These are C2G_SpriteChangeAction and C2G_ClientRevive.
# 123 is SCMapChange/csmap_change: numeric role/gate/map/position/direction,
# result and attempt. Its gate=-1 reply to S162 is part of ordinary revival;
# retaining it distinguishes that reply from a normal journaled gate request.
CLIENT_PAYLOAD_COMMANDS = frozenset((107, 112, 123, 124, 150, 160, 413, 45009, 50008, 50011))
# session/remote.cpp, transition.cpp, world.cpp and timing ACK 613.
# 131 is SCModGoods (eight numeric bag-delta fields); 45015 is
# G2C_SpriteBuff (actor/skill/effect/start/duration/level/add-or-remove and
# server-generated property text). Reviewed GameServer c0f5a92 schemas.
# 119 is MonsterRealiveData (eight integers, own HP at field 6); 166 is
# SpriteLifeChangeData (seven integers); 183 is only the ASCII actor ID;
# 50007 is G2C_SpriteChangeAction (five integers). This retains actual
# death/revive/posture/vitals evidence without the free-text 50010 dialog.
# Do not include login/role snapshots or arbitrary chat packets.
# 122 identifies a source monster actor; 147 is its owned ground pack.
# 130 is typed bag addition (including item properties), 148 its removal
# recipient, and 150 echoes own role + requested GoodsID (not a bag DB ID).
# 122/130/147 may be compressed; the independent Oracle inflates them with
# the same reviewed size bound. No login or player profile is retained.
SERVER_PAYLOAD_COMMANDS = frozenset((107, 119, 122, 123, 130, 131, 138, 147, 148, 150, 162, 166, 183, 413, 613,
                                     45009, 45014, 45015, 45019, 45022, 50007))


class FrameAudit:
    def __init__(self, client):
        self.client = client
        self.pending = bytearray()

    def feed(self, chunk):
        self.pending.extend(bytes(x ^ 0x8c for x in chunk) if self.client else chunk)
        while len(self.pending) >= 4:
            size = struct.unpack_from('<I', self.pending)[0]
            if not (7 if self.client else 2) <= size <= 131071:
                raise RuntimeError('invalid QA wire frame length')
            if len(self.pending) < size + 4:
                break
            frame = bytes(self.pending[:size+4]); del self.pending[:size+4]
            cmd = struct.unpack_from('<H', frame, 4)[0]
            if self.client:
                if ((zlib.crc32(frame[7:]) % 255) ^ (cmd % 255)) != frame[6]:
                    raise RuntimeError('invalid QA client frame checksum')
                # Never retain token/login/role creation or other arbitrary data.
                yield cmd, frame[11:].hex() if cmd in CLIENT_PAYLOAD_COMMANDS else None
            elif cmd in SERVER_PAYLOAD_COMMANDS:
                yield cmd, frame[6:].hex()


async def serve(output, ready, *, upstream_port=23011):
    seq = connection = 0
    with output.open('x', buffering=1) as audit:
        def emit(conn, kind, **fields):
            nonlocal seq
            seq += 1
            audit.write(json.dumps({'seq':seq,'conn':conn,'kind':kind,
                                   'mono_ns':time.monotonic_ns(),**fields},separators=(',',':'))+'\n')

        async def handle(client_reader, client_writer):
            nonlocal connection
            connection += 1; conn = connection; emit(conn,'open')
            upstream_writer = None
            try:
                upstream_reader, upstream_writer = await asyncio.open_connection('127.0.0.1',upstream_port)
                async def pump(reader, writer, from_client):
                    parser = FrameAudit(from_client)
                    while data := await reader.read(32768):
                        for cmd, payload in parser.feed(data):
                            emit(conn,'C' if from_client else 'S',cmd=cmd,
                                 **({'hex':payload} if payload is not None else {}))
                        writer.write(data); await writer.drain()
                    if parser.pending:
                        raise RuntimeError('truncated QA wire frame at EOF')
                tasks = [asyncio.create_task(pump(client_reader,upstream_writer,True)),
                         asyncio.create_task(pump(upstream_reader,client_writer,False))]
                done,pending = await asyncio.wait(tasks,return_when=asyncio.FIRST_COMPLETED)
                for task in pending: task.cancel()
                await asyncio.gather(*pending,return_exceptions=True)
                for task in done: task.result()
            except Exception as exc:
                # Exception text may include connection internals; no payload.
                emit(conn,'error',error=type(exc).__name__)
            finally:
                for writer in (client_writer,upstream_writer):
                    if writer:
                        writer.close()
                        try: await writer.wait_closed()
                        except (ConnectionError,OSError): pass
                emit(conn,'close')

        server=await asyncio.start_server(handle,'127.0.0.1',0,limit=262144)
        ready.write_text(str(server.sockets[0].getsockname()[1])+'\n')
        async with server: await server.serve_forever()


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output',type=Path,required=True)
    p.add_argument('--ready',type=Path,required=True)
    args=p.parse_args()
    asyncio.run(serve(args.output,args.ready))
