import uuid


def main() -> None:
    # Generates a random UUID (UUIDv4) suitable for Alpaca UniqueID.
    # Print only the UUID string for easy copy/paste into config.h.
    print(str(uuid.uuid4()))


if __name__ == "__main__":
    main()
