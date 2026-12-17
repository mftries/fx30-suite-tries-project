#!/bin/bash
exec /usr/bin/osascript \
  -e 'activate' \
  -e 'display dialog "O TRIES PROJECT FX30 Suite precisa da sua senha do Mac para assumir a camera pelo USB." default answer "" with hidden answer with title "TRIES PROJECT — FX30 Suite" with icon caution buttons {"Cancelar", "OK"} default button "OK" cancel button "Cancelar"' \
  -e 'text returned of result'
