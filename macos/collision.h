#pragma once
struct tCollisionLevel;
namespace mafia {
tCollisionLevel *loadCollision(int file, unsigned &size);
void freeCollision(tCollisionLevel *);
}
