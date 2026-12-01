import subprocess
import sys

for arguments, status, reason in (([], 0, b'shared registry'),
                                  (['registration'], 86, b'execution domain cannot change'),
                                  (['lifecycle'], 86, b'cannot use the GameOS thread lifecycle'),
                                  (['dma'], 86, b'isolated SPU channel requires its verified firmware producer'),
                                  (['read'], 86, b'isolated SPU channel requires its verified firmware producer'),
                                  (['count'], 86, b'isolated SPU channel requires its verified firmware producer'),
                                  (['stop-domain'], 86, b'unknown SPU execution domain'),
                                  (['domain'], 86, b'unknown SPU execution domain'),
                                  (['no-producer'], 86, b'isolated SPU STOP has no service producer'),
                                  (['service'], 86, b'isolated SPU STOP service rejected'),
                                  (['resume'], 86, b'unprepared isolated SPU resume target')):
    result = subprocess.run([sys.argv[1], 'spu_isolation', *arguments], capture_output=True, timeout=10)
    assert result.returncode == status and reason in result.stdout + result.stderr, (arguments, result.returncode, result.stderr[-2000:])
