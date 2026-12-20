// Lo que RtRules.cmake tiene que rechazar: el test rt_rules_rechaza pasa
// sólo si lo encuentra todo. No se compila.
void spin (bool& ready) noexcept
{
    for (;;)
        if (ready)
            break;
    while (true)
        ready = ! ready;
    while (1)
        ready = ! ready;
    do
    {
        ready = ! ready;
    } while (ready);
again:
    goto again;
}
